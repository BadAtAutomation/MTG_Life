#pragma once
// Power off and wake up. "Off" is the ESP32's deep sleep: nearly everything
// stops, the touch controller stays awake, and a triple tap restarts the board.
//
// Any touch wakes the chip. A wake stub, which runs before the slow part of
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

// Runs from low-power memory straight after waking, so it may only use that
// memory, the chip's ROM and registers.
static void RTC_IRAM_ATTR countTaps() {
    esp_default_wake_deep_sleep();
    stubRuns = stubRuns + 1;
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
// `timerSeconds` also wakes the board after that long, for testing.
[[noreturn]] inline void deepSleep(uint32_t timerSeconds = 0) {
    drive(board::PIN_BACKLIGHT, 0);
    drive(board::PIN_AMP_OFF, 1);
    drive(board::PIN_TOUCH_RESET, 1);  // keeps the touch controller running
    hold(board::PIN_BACKLIGHT, true);
    hold(board::PIN_AMP_OFF, true);
    hold(board::PIN_TOUCH_RESET, true);
    gpio_deep_sleep_hold_en();

    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // for the pull-up
    if (board::TOUCH_INT_PULLUP) {
        rtc_gpio_pullup_en(board::PIN_TOUCH_INT);
        rtc_gpio_pulldown_dis(board::PIN_TOUCH_INT);
    }
    esp_sleep_enable_ext0_wakeup(board::PIN_TOUCH_INT, 0);
    if (timerSeconds) esp_sleep_enable_timer_wakeup(1000000ULL * timerSeconds);
    esp_set_deep_sleep_wake_stub(&countTaps);
    esp_deep_sleep_start();
}

// Call first thing at startup. Returns true if taps powered the board on. Does
// not return if a touch woke it without enough taps. The reset button and
// plugging in always start the board normally.
inline bool wake() {
    const bool byTouch = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0;
    if (byTouch && !wakeAccepted) {
        // Sleeping with a finger still down would wake it again at once. The
        // pins are still held, so the screen stays dark meanwhile.
        rtc_gpio_deinit(board::PIN_TOUCH_INT);
        for (int i = 0; i < 3000 && !touchIdle(); i++) delay(10);
        deepSleep();
    }
    gpio_deep_sleep_hold_dis();
    hold(board::PIN_AMP_OFF, false);
    hold(board::PIN_TOUCH_RESET, false);
    hold(board::PIN_BACKLIGHT, false);
    rtc_gpio_deinit(board::PIN_TOUCH_INT);
    drive(board::PIN_AMP_OFF, 1);  // nothing plays sound yet
    return byTouch;
}

}  // namespace power
