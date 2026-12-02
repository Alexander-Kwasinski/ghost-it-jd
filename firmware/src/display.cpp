#include <Arduino.h>
#include <SPI.h>
#include <U8g2lib.h>
#include <math.h>
#include <stdio.h>

#include "display.h"
#include "pins.h"
#include "spi_bus.h"
#include "config.h"

U8G2_SSD1309_128X64_NONAME0_F_4W_HW_SPI oled(
    U8G2_R0,
    OLED_CS,
    OLED_DC,
    OLED_RST
);

// The audio task reads the SD card on the same SPI bus.
static void sendFrame() {
    SpiBusLock lock;
    oled.sendBuffer();
}

// ---------- Half-circle radar layout ----------
// The radar is a dome sitting on the bottom edge of the screen.
// 0 degrees points straight up (where the player is facing),
// -90 is far left, +90 is far right.
static const int RADAR_X = 64;
static const int RADAR_Y = 62;          // center of the dome (bottom edge)
static const int RADAR_RADIUS = 48;
static const int GHOST_RADIUS = 32;     // how far from center the ghost sits

// A ghost farther than this off-center is pinned to the edge of the dome.
static const float RADAR_VIEW_DEG = 80.0f;

// Sweep moves back and forth across the dome (degrees per millisecond).
static const float SWEEP_DEG_PER_MS = 0.12f;

// Turn arrows.
static const unsigned long ARROW_BLINK_MS = 200;
static const int ARROW_CENTER_Y = 40;
static const int ARROW_HALF_HEIGHT = 8;
static const int ARROW_DEPTH = 7;       // how far the point sticks out
static const int ARROW_THICKNESS = 3;
static const int ARROW_SPACING = 7;     // distance between the two chevrons

static float sweepAngle = -90.0f;
static float sweepDirection = 1.0f;
static unsigned long lastFrameMs = 0;
static unsigned long pingStartedMs = 0;
static float previousSweepAngle = -90.0f;

static bool radarStarted = false;
static bool pingActive = false;


static float clampf(float value, float low, float high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}


// Convert a radar angle (0 = up, + = right) and distance to screen x/y.
static void radarPoint(float angleDeg, int radius, int &x, int &y) {
    float radians = angleDeg * PI / 180.0f;

    x = RADAR_X + (int)lroundf(sinf(radians) * radius);
    y = RADAR_Y - (int)lroundf(cosf(radians) * radius);
}


static bool insideDome(int x, int y) {
    int dx = x - RADAR_X;
    int dy = y - RADAR_Y;

    return (y <= RADAR_Y) && (dx * dx + dy * dy <= RADAR_RADIUS * RADAR_RADIUS);
}


static void drawCentered(const char *text, int y) {
    int x = (128 - oled.getStrWidth(text)) / 2;

    if (x < 0) x = 0;

    oled.drawStr(x, y, text);
}


// Draw the dome outline, inner rings, base line, and the aim markers.
static void drawRadarBase() {
    const uint8_t upperHalf = U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT;

    oled.drawCircle(RADAR_X, RADAR_Y, RADAR_RADIUS, upperHalf);
    oled.drawCircle(RADAR_X, RADAR_Y, 32, upperHalf);
    oled.drawCircle(RADAR_X, RADAR_Y, 16, upperHalf);

    // Flat bottom edge of the dome.
    oled.drawHLine(RADAR_X - RADAR_RADIUS, RADAR_Y, RADAR_RADIUS * 2 + 1);

    // Dotted center line: line the ghost up with this.
    for (int y = RADAR_Y - RADAR_RADIUS; y < RADAR_Y; y += 3) {
        oled.drawPixel(RADAR_X, y);
    }

    // The "player" at the bottom center.
    oled.drawDisc(RADAR_X, RADAR_Y, 2);
}


// Draw a dotted ring around the ghost. Pixels outside the dome are skipped.
static void drawPingRing(int x, int y, int radius) {
    for (int angle = 0; angle < 360; angle += 15) {

        float radians = angle * PI / 180.0f;

        int px = x + (int)(cosf(radians) * radius);
        int py = y + (int)(sinf(radians) * radius);

        if (insideDome(px, py)) {
            oled.drawPixel(px, py);
        }
    }
}


// One thick chevron. pointsRight = true draws ">", false draws "<".
// tipX is the x of the point.
static void drawChevron(int tipX, bool pointsRight) {
    int step = pointsRight ? -1 : 1;    // direction from tip toward the arms

    for (int t = 0; t < ARROW_THICKNESS; t++) {
        int x = tipX + step * t;
        int armX = x + step * ARROW_DEPTH;

        oled.drawLine(x, ARROW_CENTER_Y, armX, ARROW_CENTER_Y - ARROW_HALF_HEIGHT);
        oled.drawLine(x, ARROW_CENTER_Y, armX, ARROW_CENTER_Y + ARROW_HALF_HEIGHT);
    }
}


// "<<" in the left corner or ">>" in the right corner.
static void drawTurnArrows(bool turnRight) {
    if (turnRight) {
        drawChevron(126, true);
        drawChevron(126 - ARROW_SPACING, true);
    }
    else {
        drawChevron(1, false);
        drawChevron(1 + ARROW_SPACING, false);
    }
}


// Move the sweep back and forth between -90 and +90.
static void advanceSweep(float amount) {
    previousSweepAngle = sweepAngle;

    sweepAngle += sweepDirection * amount;

    if (sweepAngle > 90.0f) {
        sweepAngle = 180.0f - sweepAngle;
        sweepDirection = -1.0f;
    }
    else if (sweepAngle < -90.0f) {
        sweepAngle = -180.0f - sweepAngle;
        sweepDirection = 1.0f;
    }

    sweepAngle = clampf(sweepAngle, -90.0f, 90.0f);
}


void display_init() {
    oled.begin();
    oled.setContrast(180);

    radarStarted = false;
    pingActive = false;
    sweepAngle = -90.0f;
    previousSweepAngle = -90.0f;
    sweepDirection = 1.0f;
}

void display_show_title() {
    oled.clearBuffer();

    oled.setFont(u8g2_font_7x14B_tf);
    drawCentered("GHOST-IT!", 25);

    oled.setFont(u8g2_font_6x10_tf);
    drawCentered("PRESS START", 45);

    sendFrame();
}

// ghostDirectionDeg: where the ghost is relative to the player.
// Negative = to the left, positive = to the right, 0 = straight ahead.
void display_update_radar(int score, int lives, bool showGhost, float ghostDirectionDeg) {
    unsigned long now = millis();

    if (!radarStarted) {
        radarStarted = true;
        lastFrameMs = now;
    }

    unsigned long elapsed = now - lastFrameMs;

    // Update the OLED approximately 25 times per second.
    if (elapsed < 40) {
        return;
    }

    lastFrameMs = now;

    advanceSweep(elapsed * SWEEP_DEG_PER_MS);

    // Keep the ghost on screen. If it's past the edge, pin it there.
    bool ghostPinned = fabsf(ghostDirectionDeg) > RADAR_VIEW_DEG;
    float ghostDrawDeg = clampf(ghostDirectionDeg, -RADAR_VIEW_DEG, RADAR_VIEW_DEG);


    // Ping when the sweep passes over the ghost.
    if (showGhost) {
        float low = fminf(previousSweepAngle, sweepAngle) - 1.0f;
        float high = fmaxf(previousSweepAngle, sweepAngle) + 1.0f;


        if (ghostDrawDeg >= low && ghostDrawDeg <= high) {
            pingStartedMs = now;
            pingActive = true;
        }
    }
    else {
        pingActive = false;
    }


    // Prepare the status text.
    char livesText[12];
    char scoreText[16];

    snprintf(livesText, sizeof(livesText), "L:%d/3", lives);
    snprintf(scoreText, sizeof(scoreText), "S:%03d", score);


    oled.clearBuffer();

    // Lives and score stay at the top.
    oled.setFont(u8g2_font_5x7_tf);

    oled.drawStr(1, 8, livesText);
    oled.drawStr(98, 8, scoreText);


    drawRadarBase();

    // Sweep line.
    int beamX, beamY;
    radarPoint(sweepAngle, RADAR_RADIUS, beamX, beamY);
    oled.drawLine(RADAR_X, RADAR_Y, beamX, beamY);


    // Ghost and turn arrows only during SCAN IT.
    if (showGhost) {

        int ghostX, ghostY;
        radarPoint(ghostDrawDeg, GHOST_RADIUS, ghostX, ghostY);

        // Expanding ping effect after the sweep passes the ghost.
        if (pingActive) {

            unsigned long pingAge = now - pingStartedMs;

            if (pingAge < 650) {

                int ringRadius = 2 + (int)(pingAge / 65);

                drawPingRing(ghostX, ghostY, ringRadius);

                if (pingAge > 100 && pingAge < 600) {
                    drawPingRing(ghostX, ghostY, ringRadius / 2 + 2);
                }
            }
            else {
                pingActive = false;
            }
        }

        // Solid ghost when it's in view; hollow when it's pinned at the edge.
        oled.drawCircle(ghostX, ghostY, 4);

        if (!ghostPinned) {
            oled.drawDisc(ghostX, ghostY, 2);
        }

        // Blinking arrows pointing the way to turn, until the ghost is lined up.
        bool aligned = fabsf(ghostDirectionDeg) <= SCAN_HIT_DEG;
        bool blinkOn = ((now / ARROW_BLINK_MS) % 2) == 0;

        if (!aligned && blinkOn) {
            drawTurnArrows(ghostDirectionDeg > 0.0f);
        }
    }

    sendFrame();
}

void display_show_game_over(int finalScore)
{
    char scoreText[24];
    snprintf(scoreText, sizeof(scoreText), "FINAL SCORE: %d", finalScore);

    oled.clearBuffer();

    oled.setFont(u8g2_font_7x14B_tf);
    drawCentered("GAME OVER", 20);

    oled.setFont(u8g2_font_6x10_tf);
    drawCentered(scoreText, 36);
    drawCentered("Press start to retry", 54);

    sendFrame();
}

void display_show_you_win(int finalScore)
{
    char scoreText[24];
    snprintf(scoreText, sizeof(scoreText), "FINAL SCORE: %d", finalScore);

    oled.clearBuffer();

    oled.setFont(u8g2_font_7x14B_tf);
    drawCentered("YOU WIN!", 20);

    oled.setFont(u8g2_font_6x10_tf);
    drawCentered(scoreText, 36);
    drawCentered("Press start to replay", 54);

    sendFrame();
}


void display_show_error(const char *title, const char *message)
{
    oled.clearBuffer();

    oled.setFont(u8g2_font_7x14B_tf);
    drawCentered(title, 24);

    oled.setFont(u8g2_font_6x10_tf);
    drawCentered(message, 45);

    sendFrame();
}