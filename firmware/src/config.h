#pragma once

// The commands the game can issue, and what the player can do
enum Command {
  SCAN,
  TRAP,
  PURGE
};

// The three game states
enum GameState {
  IDLE,
  PLAYING,
  GAME_OVER
};

// Response timer.
constexpr unsigned long START_RESPONSE_MS = 5000;
constexpr unsigned long MIN_RESPONSE_MS = 2500;
constexpr unsigned long RESPONSE_STEP_MS = 250;

// Game progression.
constexpr int COMMANDS_PER_SPEEDUP = 10;
constexpr int MAX_COMMANDS = 100;

// Input and motion.
constexpr unsigned long DEBOUNCE_MS = 50;
constexpr float SCAN_THRESHOLD_DPS = 200.0f;

// SCAN IT radar.
// The MPU6050 reports a left (counter-clockwise) turn as positive, but the
// radar draws positive angles on the right. -1 flips it so the ghost slides
// toward the center when you turn toward it. If the ghost ever moves the
// wrong way (for example, the sensor is mounted upside down), change to 1.0f.
constexpr float SCAN_TURN_SIGN = -1.0f;

// How close (degrees) the player must face the ghost to find it.
constexpr float SCAN_HIT_DEG = 15.0f;

// Ghosts spawn this many degrees to the left or right of where the player
// faces. Anything past the edge of the half-circle is shown pinned to that
// side (hollow) until the player turns close enough to bring it into view.
// Kept under 180 so the ghost never starts directly behind the player,
// where "left" and "right" would be a coin flip.
constexpr float GHOST_SPAWN_MIN_DEG = 25.0f;
constexpr float GHOST_SPAWN_MAX_DEG = 170.0f;