#pragma once
// Battery level. Where a board can measure it, the cell goes through two equal
// resistors to a pin (see the board's header), so the pin reads half the battery
// voltage. Nothing tells the processor whether the battery is charging.
#include <stdint.h>

namespace battery {

constexpr int DIVIDER = 2;

// Readings outside this range can't be a working single-cell lithium battery.
constexpr int MIN_MV = 2500;
constexpr int MAX_MV = 4600;

// An estimate from the resting voltage of a lithium polymer cell. Returns -1
// if there is no believable battery.
inline int percent(int millivolts) {
    if (millivolts < MIN_MV || millivolts > MAX_MV) return -1;
    static const struct {
        int mv, pct;
    } CURVE[] = {{3300, 0},  {3600, 5},  {3700, 12}, {3750, 25}, {3790, 35},
                 {3840, 50}, {3920, 65}, {3980, 75}, {4100, 90}, {4180, 100}};
    if (millivolts <= CURVE[0].mv) return 0;
    for (int i = 1; i < 10; i++) {
        if (millivolts <= CURVE[i].mv) {
            const int span = CURVE[i].mv - CURVE[i - 1].mv;
            const int rise = CURVE[i].pct - CURVE[i - 1].pct;
            return CURVE[i - 1].pct + (millivolts - CURVE[i - 1].mv) * rise / span;
        }
    }
    return 100;
}

}  // namespace battery

#ifdef ARDUINO
#include <Arduino.h>

#include "board.h"

namespace battery {

// The average of several readings, in millivolts at the battery.
inline int readMillivolts() {
    if (board::BATTERY_PIN < 0) return 0;  // reads as "no battery"
    uint32_t total = 0;
    for (int i = 0; i < 16; i++) total += analogReadMilliVolts(board::BATTERY_PIN);
    return total / 16 * DIVIDER;
}

}  // namespace battery
#endif
