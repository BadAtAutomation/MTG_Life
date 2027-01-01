// Touch test: tap the targets and draw. Dots should appear under your finger.
#include <Arduino.h>

#include "../src/board.h"

static Display lcd;

// CLEAR button, bottom center
static constexpr int BTN_X = 110, BTN_Y = 200, BTN_W = 100, BTN_H = 36;

static void drawTarget(int x, int y, const char* label, int labelX, int labelY) {
    lcd.drawCircle(x, y, 12, TFT_WHITE);
    lcd.drawFastHLine(x - 16, y, 33, TFT_WHITE);
    lcd.drawFastVLine(x, y - 16, 33, TFT_WHITE);
    lcd.drawString(label, labelX, labelY);
}

static void drawScreen() {
    lcd.fillScreen(TFT_BLACK);
    lcd.setTextDatum(lgfx::middle_center);
    lcd.setFont(&fonts::FreeSans9pt7b);
    lcd.setTextColor(TFT_WHITE);

    const int w = lcd.width(), h = lcd.height();
    drawTarget(20, 20, "1", 48, 20);
    drawTarget(w - 21, 20, "2", w - 49, 20);
    drawTarget(w - 21, h - 21, "3", w - 49, h - 21);
    drawTarget(20, h - 21, "4", 48, h - 21);
    drawTarget(w / 2, h / 2, "5", w / 2 + 28, h / 2);

    lcd.drawRoundRect(BTN_X, BTN_Y, BTN_W, BTN_H, 6, TFT_YELLOW);
    lcd.setTextColor(TFT_YELLOW);
    lcd.drawString("CLEAR", BTN_X + BTN_W / 2, BTN_Y + BTN_H / 2);
}

void setup() {
    Serial.begin(115200);
    lcd.init();
    lcd.setRotation(1);  // landscape, 320x240
    lcd.setBrightness(200);
    if (board::CALIBRATE_TOUCH) {
        uint16_t data[8];
        lcd.calibrateTouch(data, TFT_YELLOW, TFT_BLACK, 24);
    }
    drawScreen();
    Serial.printf("Touch test ready, touch driver %s\n", lcd.touch() ? "set up" : "missing");
}

void loop() {
    static bool wasDown = false;
    int32_t x = 0, y = 0;
    const bool down = lcd.getTouch(&x, &y);

    if (down) {
        if (!wasDown) {
            Serial.printf("TAP x=%d y=%d\n", static_cast<int>(x), static_cast<int>(y));
        }
        if (!wasDown && x >= BTN_X && x < BTN_X + BTN_W && y >= BTN_Y && y < BTN_Y + BTN_H) {
            drawScreen();
        } else {
            lcd.fillCircle(x, y, 3, TFT_GREEN);
            lcd.setFont(&fonts::FreeSans9pt7b);
            lcd.setTextColor(TFT_CYAN, TFT_BLACK);
            lcd.setTextPadding(150);
            lcd.drawString("x=" + String(x) + "  y=" + String(y), lcd.width() / 2, 60);
            lcd.setTextPadding(0);
        }
    }
    wasDown = down;
    delay(10);
}
