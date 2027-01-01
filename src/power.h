#pragma once
// Power off and wake up. "Off" is the ESP32's deep sleep: nearly everything
// stops, and a triple tap, the BOOT button or either one restarts the board, as chosen
// in Settings.
//
// With taps, the touch controller stays awake and any touch wakes the chip. A wake stub, which runs before the slow part of
// startup, counts the taps so that quick ones aren't missed. Without three, the
// board goes back to sleep with the screen still off.
#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_rom_sys.h>
#include <esp_sleep.h>
#include <soc/rtc_io_reg.h>
#include <soc/soc.h>

#include "board.h"
#include "tapwake.h"

namespace power {

// Kept through deep sleep. Include this header from one source file only.
RTC_DATA_ATTR static int wakeTaps = 0;       // taps counted at the last wake-up
RTC_DATA_ATTR static int wakeAccepted = 0;   // whether that was enough
RTC_DATA_ATTR static int wakeLineFree = 0;   // no finger was down when counting ended
RTC_DATA_ATTR static uint32_t stubRuns = 0;  // how often the wake stub has run
// What may turn the board on from the current sleep.
RTC_DATA_ATTR static bool tapsWake = true;
RTC_DATA_ATTR static bool buttonWakes = false;

// Runs from low-power memory straight after waking, so it may only use that
// memory, the chip's ROM and registers.
static void RTC_IRAM_ATTR countTaps() {
    esp_default_wake_deep_sleep();
    stubRuns = stubRuns + 1;
    // The button was pressed, so there are no taps to wait for.
    if (buttonWakes &&
        !((REG_GET_FIELD(RTC_GPIO_IN_REG, RTC_GPIO_IN_NEXT) >> board::BOOT_BUTTON_RTC) & 1)) {
        wakeTaps = 0;
        wakeAccepted = 0;
        return;
    }
    tapwake::Counter counter;
    tapwake::start(counter);
    tapwake::Result result = tapwake::Counting;
    while (result == tapwake::Counting) {
        esp_rom_delay_us(1000);
        const bool touched =
            !((REG_GET_FIELD(RTC_GPIO_IN_REG, RTC_GPIO_IN_NEXT) >> board::TOUCH_INT_RTC) & 1);
        result = tapwake::step(counter, touched);
    }
    wakeTaps = counter.taps;
    wakeAccepted = result == tapwake::Accepted;
    wakeLineFree = !counter.down;
    // Startup carries on; wake() sends the board back to sleep if need be.
}

inline void drive(gpio_num_t pin, int level) {
    if (pin == GPIO_NUM_NC) return;  // the board has no such pin
    gpio_reset_pin(pin);  // also disconnects it from the PWM that drives the backlight
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, level);
}

inline void hold(gpio_num_t pin, bool on) {
    if (pin == GPIO_NUM_NC) return;
    if (on) gpio_hold_en(pin);
    else gpio_hold_dis(pin);
}

// True when no finger is on the screen, so sleeping won't wake straight away.
inline bool touchIdle() {
    pinMode(board::PIN_TOUCH_INT, board::TOUCH_INT_PULLUP ? INPUT_PULLUP : INPUT);
    return digitalRead(board::PIN_TOUCH_INT) == HIGH;
}

// Does not return. The screen must already be asleep and the radios stopped.
// `byTaps` and `byButton` say what wakes it; with neither, taps do. `timerSeconds` also
// wakes the board after that long, for testing.
[[noreturn]] inline void deepSleep(bool byTaps, bool byButton, uint32_t timerSeconds = 0) {
    if (!byButton) byTaps = true;
    tapsWake = byTaps;
    buttonWakes = byButton;
    drive(board::PIN_BACKLIGHT, 0);
    drive(board::PIN_AMP_OFF, 1);
    // Held in reset when taps are ignored, which saves a little power.
    drive(board::PIN_TOUCH_RESET, byTaps ? 1 : 0);
    drive(board::PIN_TOUCH_SELECT, 1);
    hold(board::PIN_BACKLIGHT, true);
    hold(board::PIN_AMP_OFF, true);
    hold(board::PIN_TOUCH_RESET, true);
    hold(board::PIN_TOUCH_SELECT, true);
    gpio_deep_sleep_hold_en();

    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // for the pull-up
    if (byTaps) {
        if (board::TOUCH_INT_PULLUP) {
            rtc_gpio_pullup_en(board::PIN_TOUCH_INT);
            rtc_gpio_pulldown_dis(board::PIN_TOUCH_INT);
        }
        esp_sleep_enable_ext0_wakeup(board::PIN_TOUCH_INT, 0);
    }
    if (byButton) {
        rtc_gpio_pullup_en(board::PIN_BOOT_BUTTON);
        rtc_gpio_pulldown_dis(board::PIN_BOOT_BUTTON);
        // The second kind of wake-up, so it works alongside the touch line. Mode 0
        // wakes on a low pin: its name differs between chips, and one pin makes
        // "all low" and "any low" the same.
        esp_sleep_enable_ext1_wakeup(1ULL << board::PIN_BOOT_BUTTON, static_cast<esp_sleep_ext1_wakeup_mode_t>(0));
    }
    if (timerSeconds) esp_sleep_enable_timer_wakeup(1000000ULL * timerSeconds);
    esp_set_deep_sleep_wake_stub(byTaps ? &countTaps : &esp_default_wake_deep_sleep);
    esp_deep_sleep_start();
}

// Call first thing at startup. Returns true if taps powered the board on. Does
// not return if a touch woke it without enough taps. The reset button and
// plugging in always start the board normally.
inline bool wake() {
    const bool byTouch = tapsWake && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0;
    if (byTouch && !wakeAccepted) {
        // Sleeping with a finger still down would wake it again at once. The
        // pins are still held, so the screen stays dark meanwhile.
        rtc_gpio_deinit(board::PIN_TOUCH_INT);
        for (int i = 0; i < 3000 && !touchIdle(); i++) delay(10);
        deepSleep(true, buttonWakes);
    }
    gpio_deep_sleep_hold_dis();
    hold(board::PIN_AMP_OFF, false);
    hold(board::PIN_TOUCH_RESET, false);
    hold(board::PIN_TOUCH_SELECT, false);
    hold(board::PIN_BACKLIGHT, false);
    rtc_gpio_deinit(board::PIN_TOUCH_INT);
    rtc_gpio_deinit(board::PIN_BOOT_BUTTON);
    drive(board::PIN_AMP_OFF, 1);  // nothing plays sound yet
    return byTouch;
}

}  // namespace power
