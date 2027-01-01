#pragma once
// LCDWIKI ES3C28P: ESP32-S3, 2.8" 240x320 ILI9341V, FT6336 capacitive touch.
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <driver/gpio.h>

// The file in a release that holds this board's program, for updates over Wi-Fi.
// Boards already in use ask for this name, so it must not change.
#define BOARD_UPDATE_FILE "mtg-life-app.bin"

namespace board {

// Pins from the LCDWIKI ES3C28P pinout.
constexpr gpio_num_t PIN_AMP_OFF = GPIO_NUM_1;  // speaker amplifier, high = off
constexpr gpio_num_t PIN_TOUCH_INT = GPIO_NUM_17;  // low while touched
constexpr gpio_num_t PIN_TOUCH_RESET = GPIO_NUM_18;
constexpr gpio_num_t PIN_BOOT_BUTTON = GPIO_NUM_0;  // low while pressed
constexpr int BOOT_BUTTON_RTC = 0;   // GPIO0 is RTC_GPIO0
constexpr gpio_num_t PIN_BACKLIGHT = GPIO_NUM_45;
constexpr gpio_num_t PIN_TOUCH_SELECT = GPIO_NUM_NC;  // the touch chip is on I2C
constexpr bool TOUCH_INT_PULLUP = true;  // the chip provides the pull-up
// The interrupt pin's number among the low-power pins; on the S3 it is the same.
constexpr int TOUCH_INT_RTC = 17;

// The cell goes through two equal 200K resistors to IO9 (from the schematic).
constexpr int BATTERY_PIN = 9;

constexpr bool CALIBRATE_TOUCH = false;  // capacitive: no calibration needed

// A computer is connected. A plain charger can't be detected.
inline bool onUsb() { return HWCDC::isPlugged(); }

}  // namespace board

// 2.8" 240x320 ILI9341V IPS panel. Pinout from LCDWIKI ES3C28P.
class Display : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 _panel;
    lgfx::Bus_SPI _bus;
    lgfx::Light_PWM _light;
    lgfx::Touch_FT5x06 _touch;  // also drives the FT6336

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
            cfg.pin_sclk = 12;
            cfg.pin_mosi = 11;
            cfg.pin_miso = 13;
            cfg.pin_dc = 46;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs = 10;
            cfg.pin_rst = -1;  // tied to the ESP32-S3 reset line
            cfg.pin_busy = -1;
            cfg.panel_width = 240;
            cfg.panel_height = 320;
            cfg.invert = true;     // IPS panel
            cfg.rgb_order = false; // BGR
            cfg.bus_shared = false;
            _panel.config(cfg);
        }
        {
            auto cfg = _light.config();
            cfg.pin_bl = 45;
            cfg.invert = false;  // high = on
            cfg.freq = 12000;
            cfg.pwm_channel = 7;
            _light.config(cfg);
            _panel.setLight(&_light);
        }
        {
            auto cfg = _touch.config();
            cfg.i2c_port = 0;
            cfg.i2c_addr = 0x38;
            cfg.pin_sda = 16;
            cfg.pin_scl = 15;
            cfg.pin_int = 17;
            cfg.pin_rst = 18;
            cfg.freq = 400000;
            cfg.x_min = 0;
            cfg.x_max = 239;
            cfg.y_min = 0;
            cfg.y_max = 319;
            cfg.offset_rotation = 2;  // touch axes are 180 degrees from the panel's
            cfg.bus_shared = false;  // not on the LCD's SPI bus
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
        setPanel(&_panel);
    }
};
