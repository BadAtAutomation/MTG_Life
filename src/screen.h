#pragma once
// Fits the interface, drawn at ui::SCREEN_W x ui::SCREEN_H, onto the board's screen.
// A larger screen shows it enlarged and centred, and touches are mapped back.
#include <LovyanGFX.hpp>

#include "ui.h"

namespace screen {

struct Fit {
    float scale, left, top;
};

inline Fit fit(lgfx::LGFX_Device& lcd) {
    const float sx = static_cast<float>(lcd.width()) / ui::SCREEN_W;
    const float sy = static_cast<float>(lcd.height()) / ui::SCREEN_H;
    const float s = sx < sy ? sx : sy;
    return {s, (lcd.width() - ui::SCREEN_W * s) / 2, (lcd.height() - ui::SCREEN_H * s) / 2};
}

inline void present(lgfx::LGFX_Device& lcd, LGFX_Sprite& frame) {
    const Fit f = fit(lcd);
    if (f.scale == 1.0f) {
        frame.pushSprite(0, 0);
        return;
    }
    // Enlarging is slow, so only the rows that changed since the last time are sent.
    static uint8_t* shown = nullptr;
    const size_t row = ui::SCREEN_W * 2;
    const uint8_t* now = static_cast<const uint8_t*>(frame.getBuffer());
    int first = 0, last = ui::SCREEN_H - 1;
    if (!shown) {
        shown = static_cast<uint8_t*>(ps_malloc(row * ui::SCREEN_H));
        lcd.fillScreen(TFT_BLACK);
    } else {
        while (first <= last && !memcmp(shown + first * row, now + first * row, row)) first++;
        while (last >= first && !memcmp(shown + last * row, now + last * row, row)) last--;
        if (first > last) return;
    }
    if (shown) memcpy(shown + first * row, now + first * row, (last - first + 1) * row);
    const int y = static_cast<int>(f.top + first * f.scale);
    const int bottom = static_cast<int>(f.top + (last + 1) * f.scale) + 1;
    lcd.setClipRect(0, y, lcd.width(), bottom - y);
    frame.pushRotateZoom(&lcd, lcd.width() / 2.0f, lcd.height() / 2.0f, 0, f.scale, f.scale);
    lcd.clearClipRect();
}

// Turns a touch on the screen into interface coordinates.
inline void toUi(lgfx::LGFX_Device& lcd, int32_t& x, int32_t& y) {
    const Fit f = fit(lcd);
    x = constrain(static_cast<int32_t>((x - f.left) / f.scale), 0, ui::SCREEN_W - 1);
    y = constrain(static_cast<int32_t>((y - f.top) / f.scale), 0, ui::SCREEN_H - 1);
}

}  // namespace screen
