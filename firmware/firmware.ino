#include <Arduino.h>
#include <SPI.h>

#include "src/pins.h"
#include "src/config.h"
#include "src/game_logic.h"
#include "src/inputs.h"
#include "src/motion.h"
#include "src/audio_player.h"
#include "src/display.h"
#include "src/spi_bus.h"

enum class PlayPhase : uint8_t {
    WAITING_FOR_COMMAND_AUDIO,
    WAITING_FOR_ACTION,
    RESULT_PAUSE
};

// Game state
static GameState state = IDLE;
static PlayPhase phase = PlayPhase::WAITING_FOR_COMMAND_AUDIO;

static Command activeCommand;

static int livesRemaining = 3;
static float activeGhostAngle = 0.0f;

// Timing
static unsigned long commandStartedMs = 0;
static unsigned long resultStartedMs = 0;
static const unsigned long RESULT_PAUSE_MS = 450;

// START button LED blinking (title screen and game over)
static const unsigned long START_LED_BLINK_MS = 500;
static unsigned long startLedLastToggleMs = 0;
static bool startLedOn = false;

// Turning further than this during TRAP IT or PURGE IT costs a life
static const float MAX_ACTION_ROTATION_DEG = 45.0f;

// Function declarations
static void nextCommand();
static void correctAnswer();
static void loseLife();
static void finishGame(bool won);
static void startRound();

// Begin blinking the START LED, starting in the ON state
static void startLedBlinkBegin() {
    startLedOn = true;
    startLedLastToggleMs = millis();
    digitalWrite(LED_START_BUTTON, HIGH);
}

// Call every loop while waiting for START. Toggles on a fixed timer.
static void startLedBlinkUpdate() {
    if (millis() - startLedLastToggleMs >= START_LED_BLINK_MS) {
        startLedLastToggleMs = millis();
        startLedOn = !startLedOn;
        digitalWrite(LED_START_BUTTON, startLedOn ? HIGH : LOW);
    }
}

static void startLedOff() {
    startLedOn = false;
    digitalWrite(LED_START_BUTTON, LOW);
}


// Select the next command
static void nextCommand() {
    inputs_clear_events();

    motion_end_scan();

    digitalWrite(LED_GREEN, LOW);
    digitalWrite(LED_RED, LOW);

    activeCommand = game_pick_command();

    // Set audio speed based on the current difficulty.
    audio_set_speed_level(game_speed_level());

    // Play the command. The audio module pauses the theme automatically.
    audio_play_command(activeCommand);

    phase = PlayPhase::WAITING_FOR_COMMAND_AUDIO;
}


static void correctAnswer() {

    motion_end_scan();

    game_record_correct();

    bool won = game_complete_command();

    digitalWrite(LED_GREEN, HIGH);
    digitalWrite(LED_RED, LOW);

    // Check whether 100 commands have been completed.
    if (won) {
        finishGame(true);
        return;
    }

    phase = PlayPhase::RESULT_PAUSE;
    resultStartedMs = millis();
}


// Incorrect response or timeout
static void loseLife() {
    motion_end_scan();

    if (livesRemaining > 0) {
        livesRemaining--;
    }

    digitalWrite(LED_GREEN, LOW);
    digitalWrite(LED_RED, HIGH);

    if (livesRemaining == 0) {
        finishGame(false);
        return;
    }

    phase = PlayPhase::RESULT_PAUSE;
    resultStartedMs = millis();
}


// End the game
static void finishGame(bool won) {
    motion_end_scan();

    state = GAME_OVER;

    startLedBlinkBegin();

    if (won) {
        display_show_you_win(game_score());
        audio_play_win();
    }
    else {
        display_show_game_over(game_score());
        audio_play_lose();
    }
}


// Start a new round
static void startRound() {
    inputs_clear_events();

    audio_stop_all();

    game_reset();
    livesRemaining = 3;

    startLedOff();

    digitalWrite(LED_GREEN, LOW);
    digitalWrite(LED_RED, LOW);

    motion_end_scan();

    state = PLAYING;

    // Start the background theme
    audio_start_theme();

    nextCommand();
}


void setup() {
    // Initialize Serial debugging
    Serial.begin(115200);

    Serial.println();
    Serial.println("================================");
    Serial.println("       GHOST GAME STARTUP       ");
    Serial.println("================================");

    randomSeed(micros());

    pinMode(LED_GREEN, OUTPUT);
    pinMode(LED_RED, OUTPUT);
    pinMode(LED_START_BUTTON, OUTPUT);
    pinMode(LED_PURGE_BUTTON, OUTPUT);

    digitalWrite(LED_GREEN, LOW);
    digitalWrite(LED_RED, LOW);
    digitalWrite(LED_START_BUTTON, LOW);
    digitalWrite(LED_PURGE_BUTTON, LOW);

    // Deselect both SPI devices before initializing the bus
    pinMode(OLED_CS, OUTPUT);
    digitalWrite(OLED_CS, HIGH);
    pinMode(SD_CS, OUTPUT);
    digitalWrite(SD_CS, HIGH);
    SPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI, SD_CS);
    spi_bus_init();

    display_init();
    display_show_error("GHOST-IT!", "LOADING...");
    
    audio_player_init();

    inputs_init();
    motion_init();

    if (audio_player_has_error()) {
        Serial.println("ERROR: AUDIO INITIALIZATION FAILED");

        display_show_error("AUDIO ERROR", audio_player_error_message());

        while (true) {
            delay(100);
        }
    }

    if (!motion_is_ready()) {
        Serial.println("ERROR: MPU6050 INITIALIZATION FAILED");

        display_show_error("MPU6050 ERROR", "CHECK SENSOR");

        while (true) {
            delay(100);
        }
    }

    state = IDLE;

    startLedBlinkBegin();

    Serial.println("Game initialized successfully.");
    Serial.println("Input GPIO monitoring started.");
    Serial.println();

    display_show_title();
}


void loop() {
    if (audio_player_has_error()) {
        Serial.println("ERROR: AUDIO PLAYER ERROR");

        motion_end_scan();
        display_show_error("AUDIO ERROR", audio_player_error_message());

        while (true) {
            delay(100);
        }
    }

    // Update all inputs
    start_button_update();
    purge_switch_update();
    trap_switch_update();

    static unsigned long lastInputPrint = 0;

    if (millis() - lastInputPrint >= 250) {
        lastInputPrint = millis();

        Serial.print("INPUTS | ");

        Serial.print("START GPIO ");
        Serial.print(START_BUTTON);
        Serial.print(": ");
        Serial.print(digitalRead(START_BUTTON));

        Serial.print(" | PURGE GPIO ");
        Serial.print(PURGE_BUTTON);
        Serial.print(": ");
        Serial.print(digitalRead(PURGE_BUTTON));

        Serial.print(" | TRAP GPIO ");
        Serial.print(TRAP_SWITCH);
        Serial.print(": ");
        Serial.println(digitalRead(TRAP_SWITCH));
    }


    // Check for a debounced START button event
    bool startPressed = start_button_press();

    if (startPressed) {
        Serial.println(">>> START BUTTON EVENT DETECTED <<<");
    }


    motion_update();


    if (state == PLAYING) {

        bool showGhost = (activeCommand == SCAN) &&
                         (phase == PlayPhase::WAITING_FOR_ACTION);

        float direction = 0.0f;

        if (showGhost) {
            direction = motion_scan_direction(activeGhostAngle);
        }

        display_update_radar(game_score(), livesRemaining, showGhost, direction);
    }


    switch (state) {

        case IDLE:
            startLedBlinkUpdate();

            if (startPressed) {
                Serial.println("START EVENT ACCEPTED - STARTING GAME");

                startRound();
            }

            break;


        case PLAYING:

            // Wait for the command audio to finish before starting the timer
            if (phase == PlayPhase::WAITING_FOR_COMMAND_AUDIO) {

                if (audio_command_finished()) {
                    inputs_clear_events();

                    commandStartedMs = millis();
                    phase = PlayPhase::WAITING_FOR_ACTION;

                    if (activeCommand == SCAN) {
                        activeGhostAngle = game_pick_ghost_angle_deg();
                        motion_begin_scan();
                    }

                    motion_begin_scan();
                }

                break;
            }


            // Pause after each response
            if (phase == PlayPhase::RESULT_PAUSE) {

                if (millis() - resultStartedMs >= RESULT_PAUSE_MS) {
                    nextCommand();
                }

                break;
            }


            // Response timeout
            if (millis() - commandStartedMs >= (unsigned long)response_time()) {
                Serial.println("COMMAND TIMED OUT");

                loseLife();
                break;
            }


            if (activeCommand == SCAN) {

                bool purgeChanged = purge_switch_toggle();
                bool trapChanged = trap_switch_toggle();

                bool purgePressed = purgeChanged && digitalRead(PURGE_BUTTON) == HIGH;

                bool trapPressed = trapChanged && digitalRead(TRAP_SWITCH) == HIGH;

                if (purgePressed || trapPressed) {
                    Serial.println("INCORRECT INPUT DURING SCAN");

                    loseLife();
                    break;
                }

                if (motion_target_found(activeGhostAngle)) {
                    Serial.println("SCAN SUCCESS");

                    correctAnswer();
                }
            }


            // TRAP IT or PURGE IT
            else {
                if (activeCommand == PURGE) {
                    digitalWrite(LED_PURGE_BUTTON, HIGH);
                }

                if (motion_rotation_from_start() > MAX_ACTION_ROTATION_DEG) {
                    Serial.println("TURNED TOO FAR DURING TRAP/PURGE");
                    digitalWrite(LED_PURGE_BUTTON, LOW);
                    loseLife();
                    break;
                }

                bool purgeChanged = purge_switch_toggle();
                bool trapChanged = trap_switch_toggle();

                bool purgePressed = purgeChanged && digitalRead(PURGE_BUTTON) == HIGH;

                bool trapPressed = trapChanged && digitalRead(TRAP_SWITCH) == HIGH;

                if (!purgePressed && !trapPressed) {
                    break;
                }

                bool correct = (activeCommand == PURGE && purgePressed && !trapPressed) ||
                               (activeCommand == TRAP && trapPressed && !purgePressed);

                if (correct) {
                    Serial.println("CORRECT INPUT");
                    digitalWrite(LED_PURGE_BUTTON, LOW);
                    correctAnswer();
                }
                else {
                    Serial.println("INCORRECT INPUT");
                    digitalWrite(LED_PURGE_BUTTON, LOW);
                    loseLife();
                }
            }

            break;


        case GAME_OVER:

            startLedBlinkUpdate();

            if (startPressed) {
                Serial.println("RESTART EVENT DETECTED");

                startRound();
            }

            break;
    }
}