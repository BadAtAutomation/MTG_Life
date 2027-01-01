#pragma once
// Elecrow CrowPanel 3.5" (DIS05035H) V2.2: ESP32-WROVER-B, 320x480 ILI9488,
// XPT2046 resistive touch. Pins from Elecrow's V2.2 schematic.
// V2.0 and older wire the touch chip differently (MISO 12, chip select 33).
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <driver/gpio.h>

// The file in a release that holds this board's program, for updates over Wi-Fi.
#define BOARD_UPDATE_FILE "mtg-life-app-crowpanel35.bin"

namespace board {

constexpr gpio_num_t PIN_AMP_OFF = GPIO_NUM_NC;  // the amplifier is always on
constexpr gpio_num_t PIN_TOUCH_INT = GPIO_NUM_36;  // low while touched
constexpr gpio_num_t PIN_TOUCH_RESET = GPIO_NUM_NC;
constexpr gpio_num_t PIN_BOOT_BUTTON = GPIO_NUM_0;  // low while pressed
constexpr int BOOT_BUTTON_RTC = 11;  // GPIO0 is RTC_GPIO11
constexpr gpio_num_t PIN_BACKLIGHT = GPIO_NUM_27;
// Held high while asleep. Left low, the touch chip stays selected, and stray signals
// can switch off the interrupt that the taps to wake the board arrive on.
constexpr gpio_num_t PIN_TOUCH_SELECT = GPIO_NUM_12;
constexpr bool TOUCH_INT_PULLUP = false;  // input only pin; the board has a resistor
constexpr int TOUCH_INT_RTC = 0;          // GPIO36 is RTC_GPIO0

constexpr int BATTERY_PIN = -1;  // the battery is not connected to the processor

constexpr bool CALIBRATE_TOUCH = true;

// The USB socket goes to a serial adapter, so the processor can't tell.
inline bool onUsb() { return false; }

}  // namespace board

class Display : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9488 _panel;
    lgfx::Bus_SPI _bus;
    lgfx::Light_PWM _light;
    lgfx::Touch_XPT2046 _touch;

public:
    Display() {
        {
            auto cfg = _bus.config();
            cfg.spi_host = SPI2_HOST;
            cfg.spi_mode = 0;
            cfg.freq_write = 40000000;
            cfg.freq_read = 16000000;
            cfg.spi_3wire = false;
            cfg.use_lock = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk = 14;
            cfg.pin_mosi = 13;
            cfg.pin_miso = 33;  // only the touch chip sends anything back
            cfg.pin_dc = 2;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs = 15;
            cfg.pin_rst = -1;  // tied to the ESP32 reset line
            cfg.pin_busy = -1;
            cfg.panel_width = 320;
            cfg.panel_height = 480;
            cfg.invert = false;
            cfg.rgb_order = false;  // BGR
            cfg.readable = false;
            cfg.bus_shared = true;  // with the touch chip
            _panel.config(cfg);
        }
        {
            auto cfg = _light.config();
            cfg.pin_bl = 27;
            cfg.invert = false;  // high = on
            cfg.freq = 12000;
            cfg.pwm_channel = 7;
            _light.config(cfg);
            _panel.setLight(&_light);
        }
        {
            auto cfg = _touch.config();
            cfg.spi_host = SPI2_HOST;
            cfg.freq = 1000000;
            cfg.pin_sclk = 14;
            cfg.pin_mosi = 13;
            cfg.pin_miso = 33;
            cfg.pin_cs = 12;
            cfg.pin_int = 36;
            cfg.x_min = 300;  // rough; replaced by the calibration
            cfg.x_max = 3900;
            cfg.y_min = 300;
            cfg.y_max = 3900;
            cfg.bus_shared = true;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
        setPanel(&_panel);
    }

    // The touch chip shares the screen's bus, and its select pin (GPIO12) sits low
    // at power up, so it would take the screen's start-up data as commands to itself.
    // That can switch off its interrupt, and then no touch is ever noticed.
    bool init() {
        pinMode(12, OUTPUT);
        digitalWrite(12, HIGH);
        const bool ok = lgfx::LGFX_Device::init();
        uint8_t wake[3] = {0xD0, 0, 0};  // any reading switches the interrupt back on
        lgfx::spi::beginTransaction(SPI2_HOST, 1000000, 0);
        lgfx::gpio_lo(12);
        lgfx::spi::readBytes(SPI2_HOST, wake, sizeof(wake));
        lgfx::gpio_hi(12);
        lgfx::spi::endTransaction(SPI2_HOST);
        return ok;
    }
};
