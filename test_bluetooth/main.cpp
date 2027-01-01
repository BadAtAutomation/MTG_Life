// Bluetooth finder, for checking what a gadget (such as a number pad) puts on the air.
// Tap BASELINE with the gadget off, then put it in pairing mode and tap SCAN: what is
// new is listed first, in green. Everything seen is also printed over serial.
#include <Arduino.h>
#include <BLE.h>
#include <Preferences.h>
#include <soc/soc_caps.h>

#include <algorithm>
#include <set>
#include <vector>

#if SOC_BT_CLASSIC_SUPPORTED  // the S3 has Low Energy only
#include <BluetoothSerial.h>
static BluetoothSerial classicRadio;
#endif

#include "../src/board.h"

static Display lcd;

struct Device {
    String address, name, tag;
    int rssi;
    bool classic, keyboard, fresh;
};

static std::vector<Device> found;
static std::set<String> baseline;
static int page = 0;

static constexpr int BAR = 48, ROW = 30;
static const char* const BUTTONS[3] = {"BASELINE", "SCAN", "MORE"};

static int rows() { return (lcd.height() - BAR - 22) / ROW; }

static void status(const String& text) {
    lcd.fillRect(0, 0, lcd.width(), 22, TFT_BLACK);
    lcd.setFont(&fonts::Font2);
    lcd.setTextColor(TFT_YELLOW);
    lcd.setTextDatum(lgfx::middle_left);
    lcd.drawString(text, 4, 11);
}

static void draw(const String& text) {
    lcd.fillScreen(TFT_BLACK);
    status(text);
    for (int i = 0; i < rows(); i++) {
        const int at = page * rows() + i;
        if (at >= static_cast<int>(found.size())) break;
        const Device& d = found[at];
        const int y = 22 + i * ROW;
        lcd.setFont(&fonts::Font2);
        lcd.setTextDatum(lgfx::top_left);
        lcd.setTextColor(d.fresh ? TFT_GREEN : TFT_WHITE);
        String first = d.name.length() ? d.name : String("(no name)");
        if (d.keyboard) first += "   ** KEYBOARD **";
        lcd.drawString(first, 4, y);
        lcd.setTextColor(TFT_DARKGREY);
        lcd.drawString(d.address + (d.classic ? "  classic  " : "  LE  ") + String(d.rssi) + " dBm  " + d.tag,
                       4, y + 14);
    }
    const int w = lcd.width() / 3;
    for (int i = 0; i < 3; i++) {
        lcd.fillRoundRect(i * w + 3, lcd.height() - BAR + 3, w - 6, BAR - 6, 8, i == 1 ? 0x1F4E8Cu : 0x404040u);
        lcd.setFont(&fonts::FreeSansBold12pt7b);
        lcd.setTextColor(TFT_WHITE);
        lcd.setTextDatum(lgfx::middle_center);
        lcd.drawString(BUTTONS[i], i * w + w / 2, lcd.height() - BAR / 2);
    }
}

static void add(Device d) {
    for (Device& old : found) {
        if (old.address != d.address) continue;
        if (!old.name.length()) old.name = d.name;
        old.rssi = std::max(old.rssi, d.rssi);
        old.keyboard = old.keyboard || d.keyboard;
        return;
    }
    found.push_back(d);
}

static void scan() {
    found.clear();
    page = 0;
    status("Scanning Low Energy (10 seconds)...");
    BLEScan le = BLE.getScan();
    le.setActiveScan(true);
    le.setInterval(100);
    le.setWindow(99);
    for (const BLEAdvertisedDevice& a : le.startBlocking(10000)) {
        Device d{a.getAddress().toString(), a.haveName() ? a.getName() : String(), "", a.getRSSI(), false, false, false};
        const uint16_t look = a.haveAppearance() ? a.getAppearance() : 0;
        d.keyboard = a.isAdvertisingService(BLEUUID(static_cast<uint16_t>(0x1812))) || (look >> 6) == 0x0F;
        const uint16_t company = a.haveManufacturerData() ? a.getManufacturerCompanyId() : 0xFFFF;
        if (a.isAdvertisingService(BLEUUID("7b1e0001-5c2a-4f6e-9a3d-4d54474c4946"))) d.tag = "life tracker";
        else if (company == 0x004C) d.tag = "Apple";
        else if (company == 0x0006) d.tag = "Microsoft";
        Serial.printf("LE %s rssi=%d name='%s' appearance=0x%04x connectable=%d mfg=%s", d.address.c_str(), d.rssi,
                      d.name.c_str(), look, a.isConnectable(), a.getManufacturerDataString().c_str());
        for (size_t i = 0; i < a.getServiceUUIDCount(); i++) Serial.printf(" service=%s", a.getServiceUUID(i).toString().c_str());
        Serial.println();
        add(d);
    }
    le.clearResults();
#if SOC_BT_CLASSIC_SUPPORTED
    status("Scanning classic Bluetooth (8 seconds)...");
    for (const auto& c : classicRadio.discover(8000)) {
        // Device class: major 5 is a peripheral, and bit 6 of the class says keyboard.
        const bool keys = ((c.cod >> 8) & 0x1F) == 5 && (c.cod & 0x40);
        Serial.printf("CLASSIC %s rssi=%d name='%s' class=0x%06x\n", c.address.toString().c_str(),
                      static_cast<int>(c.rssi), c.name.c_str(), static_cast<unsigned>(c.cod));
        add({c.address.toString(), c.name, "", c.rssi, true, keys, false});
    }
#endif
    for (Device& d : found) d.fresh = !baseline.empty() && !baseline.count(d.address);
    // New first, then keyboards, then the nearest.
    std::sort(found.begin(), found.end(), [](const Device& a, const Device& b) {
        if (a.fresh != b.fresh) return a.fresh;
        if (a.keyboard != b.keyboard) return a.keyboard;
        return a.rssi > b.rssi;
    });
}

static String summary() {
    int fresh = 0;
    for (const Device& d : found) fresh += d.fresh;
    const int pages = std::max(1, (static_cast<int>(found.size()) + rows() - 1) / rows());
    String s = String(found.size()) + " found";
    if (!baseline.empty()) s += ", " + String(fresh) + " new since the baseline";
    return s + "   page " + String(page + 1) + "/" + String(pages);
}

void setup() {
    Serial.begin(115200);
    lcd.init();
    lcd.setRotation(1);
    lcd.setBrightness(200);
    if (board::CALIBRATE_TOUCH) {  // the calibration the life tracker saved, if there is one
        Preferences prefs;
        prefs.begin("touch", true);
        uint16_t data[8] = {};
        const bool known = prefs.getBytes("cal", data, sizeof(data)) == sizeof(data);
        prefs.end();
        if (known) lcd.setTouchCalibrate(data);
        else lcd.calibrateTouch(data, TFT_YELLOW, TFT_BLACK, 24);
    }
#if SOC_BT_CLASSIC_SUPPORTED
    classicRadio.begin("finder", true);
#endif
    BLE.begin("finder");
    draw("Gadget OFF: tap BASELINE.  Then pairing mode: tap SCAN.");
}

void loop() {
    static bool wasDown = false;
    int32_t x = 0, y = 0;
    const bool down = lcd.getTouch(&x, &y);
    if (down && !wasDown && y >= lcd.height() - BAR) {
        const int button = std::min<int>(2, x / (lcd.width() / 3));
        if (button == 2) {
            page = (page + 1) * rows() < static_cast<int>(found.size()) ? page + 1 : 0;
            draw(summary());
        } else {
            if (button == 0) baseline.clear();
            scan();
            if (button == 0) {
                for (const Device& d : found) baseline.insert(d.address);
                Serial.println("--- baseline taken");
                draw("Baseline: " + String(found.size()) + " devices. Now pairing mode, then SCAN.");
            } else {
                Serial.println("--- scan done");
                draw(summary());
            }
        }
    }
    wasDown = down;
    delay(10);
}
