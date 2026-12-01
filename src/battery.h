#pragma once
// Battery level. From the board's schematic: the cell goes through two equal
// 200K resistors to IO9, so the pin reads half the battery voltage. Nothing
// tells the processor whether the battery is charging.
#include <stdint.h>

namespace battery {

constexpr int PIN = 9;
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

namespace battery {

// The average of several readings, in millivolts at the battery.
inline int readMillivolts() {
    uint32_t total = 0;
    for (int i = 0; i < 16; i++) total += analogReadMilliVolts(PIN);
    return total / 16 * DIVIDER;
}

}  // namespace battery
#endif
