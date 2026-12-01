// Full-screen solid colors for checking image retention and panel defects.
// No text is drawn, so nothing stays in one place on the screen.
#include <Arduino.h>

#include "../src/display.h"

static Display lcd;

void setup() {
    Serial.begin(115200);
    lcd.init();
    lcd.setBrightness(200);
}

void loop() {
    static const struct { uint16_t color; const char* name; } screens[] = {
        {TFT_BLACK, "BLACK"}, {TFT_WHITE, "WHITE"}, {0x8410, "GRAY"},
        {TFT_RED, "RED"},     {TFT_GREEN, "GREEN"}, {TFT_BLUE, "BLUE"}};

    for (const auto& screen : screens) {
        lcd.fillScreen(screen.color);
        Serial.println(screen.name);
        delay(5000);
    }
}
