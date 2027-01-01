#pragma once
// This board's own screen and power settings. They aren't part of the game, so
// they aren't shared with linked boards or phones. No hardware dependencies.
#include <stdint.h>
#include <stdio.h>

namespace settings {

enum Item { Brightness, DimAfter, DimTo, AutoOff, LowPower, TurnTimer, TurnOn, ITEM_COUNT };

constexpr int CHOICES = 5;  // most choices any setting has

// What turns the board on. The values of TurnOn.
constexpr uint32_t WAKE_TAPS = 1;
constexpr uint32_t WAKE_BUTTON = 2;

struct Option {
    const char* title;
    int count;
    int fallback;  // default choice
    const char* names[CHOICES];
    uint32_t values[CHOICES];  // backlight level 0-255, or milliseconds (0 = never)
};

inline const Option& option(int item) {
    static const Option OPTIONS[ITEM_COUNT] = {
        {"BRIGHTNESS", 4, 2, {"LOW", "MEDIUM", "HIGH", "MAX"}, {60, 120, 200, 255}},
        {"DIM AFTER", 5, 2, {"30 SEC", "1 MIN", "2 MIN", "5 MIN", "NEVER"},
         {30000, 60000, 120000, 300000, 0}},
        {"DIM TO", 4, 1, {"VERY LOW", "LOW", "MEDIUM", "SCREEN OFF"}, {10, 30, 60, 0}},
        {"AUTO POWER OFF", 5, 2, {"NEVER", "15 MIN", "30 MIN", "1 HOUR", "2 HOURS"},
         {0, 900000, 1800000, 3600000, 7200000}},
        {"LOW POWER MODE", 2, 0, {"OFF", "ON"}, {0, 1}},
        {"TURN TIMER", 5, 0, {"OFF", "1 MIN", "2 MIN", "3 MIN", "5 MIN"},
         {0, 60000, 120000, 180000, 300000}},
        {"TURN ON WITH", 3, 0, {"3 TAPS", "BOOT BUTTON", "EITHER"}, {WAKE_TAPS, WAKE_BUTTON, WAKE_TAPS | WAKE_BUTTON}},
    };
    return OPTIONS[item >= 0 && item < ITEM_COUNT ? item : 0];
}

// Limits that apply in low power mode, whatever is chosen.
constexpr uint32_t LOW_POWER_BRIGHTNESS = 70;
constexpr uint32_t LOW_POWER_DIM_AFTER_MS = 30000;

struct Settings {
    int choice[ITEM_COUNT];

    Settings() {
        for (int i = 0; i < ITEM_COUNT; i++) choice[i] = option(i).fallback;
    }

    uint32_t value(int item) const { return option(item).values[choice[item]]; }
    const char* name(int item) const { return option(item).names[choice[item]]; }
    void next(int item) { choice[item] = (choice[item] + 1) % option(item).count; }

    // Replaces anything out of range with the default.
    void sanitize() {
        for (int i = 0; i < ITEM_COUNT; i++) {
            if (choice[i] < 0 || choice[i] >= option(i).count) choice[i] = option(i).fallback;
        }
    }

    uint32_t turnLimitMs() const { return value(TurnTimer); }

    bool lowPower() const { return value(LowPower) != 0; }

    // What turns the board on when it is off: one of these, or both.
    bool wakeByTaps() const { return value(TurnOn) & WAKE_TAPS; }
    bool wakeByButton() const { return value(TurnOn) & WAKE_BUTTON; }

    // What the screen actually uses.
    uint32_t brightness() const {
        const uint32_t chosen = value(Brightness);
        return lowPower() && chosen > LOW_POWER_BRIGHTNESS ? LOW_POWER_BRIGHTNESS : chosen;
    }
    uint32_t dimBrightness() const {
        // Dimming must never make the screen brighter.
        const uint32_t dim = value(DimTo);
        return dim < brightness() ? dim : brightness();
    }
    uint32_t dimAfterMs() const {
        const uint32_t chosen = value(DimAfter);
        if (!lowPower()) return chosen;
        return chosen && chosen < LOW_POWER_DIM_AFTER_MS ? chosen : LOW_POWER_DIM_AFTER_MS;
    }
    uint32_t autoOffMs() const { return value(AutoOff); }
};

}  // namespace settings
