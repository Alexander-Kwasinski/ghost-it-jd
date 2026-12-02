#include <Arduino.h>
#include "game_logic.h"

static unsigned long responseWinMs = START_RESPONSE_MS;

static int score = 0;
static int completedCommands = 0;

void game_reset() {
    responseWinMs = START_RESPONSE_MS;

    score = 0;
    completedCommands = 0;
}

void game_record_correct() {
    score++;
}

// Call once whenever a command finishes.
// Returns true when 100 commands have been completed.
bool game_complete_command() {
    completedCommands++;

    // Increase difficulty every 10 completed commands.
    if (completedCommands % COMMANDS_PER_SPEEDUP == 0) {

        if (responseWinMs <= MIN_RESPONSE_MS + RESPONSE_STEP_MS) {
            responseWinMs = MIN_RESPONSE_MS;
        }
        else {
            responseWinMs -= RESPONSE_STEP_MS;
        }
    }

    return completedCommands >= MAX_COMMANDS;
}

int game_score() {
    return score;
}

int response_time() {
    return responseWinMs;
}

int game_speed_level() {
    int level = completedCommands / COMMANDS_PER_SPEEDUP;

    if (level > 9) {
        level = 9;
    }

    return level;
}

Command game_pick_command() {
    // Select SCAN, TRAP, or PURGE.
    return static_cast<Command>(
        random((long)SCAN, (long)PURGE + 1)
    );
}

// Pick a ghost position to the left or right of the player.
// It may start outside the half-circle; the radar pins it to that side
// until the player turns toward it. Returned in 0..360.
float game_pick_ghost_angle_deg() {
    long minHundredths = (long)(GHOST_SPAWN_MIN_DEG * 100.0f);
    long maxHundredths = (long)(GHOST_SPAWN_MAX_DEG * 100.0f);

    float offset = random(minHundredths, maxHundredths + 1) / 100.0f;

    if (random(0, 2) == 0) {
        return offset;            // one side
    }

    return 360.0f - offset;       // the other side
}