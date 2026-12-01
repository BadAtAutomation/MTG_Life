#pragma once
// Counts the taps that power the board on. No hardware dependencies.
//
// It watches the touch controller's interrupt line once a millisecond. While a
// finger is down the line is either held low or pulsed, depending on the
// controller's mode, so a tap ends only after the line has stayed high a while.
//
// The functions are forced inline because the wake stub that uses them can only
// run code held in the chip's low-power memory.
#include <stdint.h>

namespace tapwake {

constexpr int TAPS_NEEDED = 3;
constexpr uint32_t RELEASED_MS = 40;     // high this long means the finger lifted
constexpr uint32_t NEXT_TAP_MS = 800;    // longest pause between taps
constexpr uint32_t LONGEST_TAP_MS = 700; // longer than this is a press, not a tap

enum Result { Counting, Accepted, Rejected };

struct Counter {
    int taps;
    bool down;
    uint32_t phaseMs;  // time since this tap started, or since the last one ended
    uint32_t highMs;   // how long the line has been high during a tap
};

// The touch that woke the chip is the first tap, still in progress.
__attribute__((always_inline)) inline void start(Counter& c) {
    c.taps = 1;
    c.down = true;
    c.phaseMs = 0;
    c.highMs = 0;
}

// Call once per millisecond. `touched` is true while the line is low.
__attribute__((always_inline)) inline Result step(Counter& c, bool touched) {
    c.phaseMs++;
    if (c.down) {
        c.highMs = touched ? 0 : c.highMs + 1;
        // Resting a finger or a bag against the screen must not count.
        if (c.phaseMs > LONGEST_TAP_MS) return Rejected;
        if (c.highMs >= RELEASED_MS) {
            if (c.taps >= TAPS_NEEDED) return Accepted;
            c.down = false;
            c.phaseMs = 0;
        }
    } else if (touched) {
        c.taps++;
        c.down = true;
        c.phaseMs = 0;
        c.highMs = 0;
    } else if (c.phaseMs > NEXT_TAP_MS) {
        return Rejected;
    }
    return Counting;
}

}  // namespace tapwake
