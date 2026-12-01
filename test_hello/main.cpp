#include <Arduino.h>

#include "../src/display.h"

static Display lcd;

static void drawHello() {
    lcd.setRotation(1);  // landscape, 320x240
    lcd.fillScreen(TFT_BLACK);
    lcd.setTextDatum(lgfx::middle_center);

    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextColor(TFT_WHITE);
    lcd.drawString("Hello, World!", lcd.width() / 2, 80);

    // Labeled bars: a mismatched label means the color settings are wrong.
    const struct { uint16_t color; const char* name; } bars[] = {
        {TFT_RED, "RED"}, {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"}};
    lcd.setFont(&fonts::FreeSansBold9pt7b);
    for (int i = 0; i < 3; i++) {
        int x = 10 + i * 102;
        lcd.fillRect(x, 140, 96, 50, bars[i].color);
        lcd.setTextColor(TFT_WHITE, bars[i].color);
        lcd.drawString(bars[i].name, x + 48, 165);
    }
}

void setup() {
    Serial.begin(115200);
    lcd.init();
    lcd.setBrightness(200);
    drawHello();
}

void loop() {
    static uint32_t seconds = 0;

    // A running counter shows the screen is still updating.
    lcd.setFont(&fonts::FreeSans9pt7b);
    lcd.setTextColor(TFT_WHITE, TFT_BLACK);
    lcd.setTextPadding(200);
    lcd.drawString("Uptime: " + String(seconds) + " s", lcd.width() / 2, 215);
    lcd.setTextPadding(0);

    Serial.printf("Hello, World! (%lu)\n", static_cast<unsigned long>(seconds++));
    delay(1000);
}
