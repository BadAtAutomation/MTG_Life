// MTG Commander life tracker.
#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>

#include <time.h>

#include "battery.h"
#include "decks.h"
#include "board.h"
#include "library.h"
#include "link.h"
#include "ota.h"
#include "portal.h"
#include "power.h"
#include "screen.h"
#include "storage.h"
#include <WiFi.h>
#include "tokencard.h"
#include "tokens.h"
#include "ui.h"

static Display lcd;
static LGFX_Sprite frame(&lcd);  // drawn off screen, so updates don't flicker
static ui::Tracker tracker(frame);
static storage::Store store;
static lib::Library library;
static web::Portal portal(tracker, library);
static net::Link boardLink(tracker);
static ota::Service updater(&portal);

// data/tokens.tsv, built into the firmware (see platformio.ini).
extern const char TOKENS_TSV[] asm("_binary_data_tokens_tsv_start");
extern const char TOKENS_TSV_END[] asm("_binary_data_tokens_tsv_end");
static tokens::Catalog tokenCatalog;
#ifdef UI_DEBUG
static LGFX_Sprite cardPicture(&lcd);
#endif

// A freshly updated program is on trial: if the board resets before loop() has run for
// PROVE_MS, the bootloader goes back to the previous version by itself.
extern "C" bool verifyRollbackLater() { return true; }
static constexpr uint32_t PROVE_MS = 8000;

static void proveProgram() {
#ifdef TEST_BAD_BOOT  // a build that crashes, to try the rollback
    if (millis() > 3000) abort();
#endif
    static bool proven = false;
    if (proven || millis() < PROVE_MS) return;
    proven = true;
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) Serial.println("Program accepted");
}

static constexpr uint32_t NORMAL_MHZ = 240;
static constexpr uint32_t LOW_POWER_MHZ = 80;  // the slowest that keeps the radios working
static constexpr uint32_t POWER_OFF_DELAY_MS = 1800;  // time to read the message

static constexpr uint32_t HOLD_MS = 600;     // first hold step, then repeats
static constexpr uint32_t RELEASE_MS = 40;   // ignores brief touch dropouts
static constexpr int DRIFT_PX = 20;          // finger wobble allowed in a tap

static uint32_t lastActivityMs = 0;
static bool dimmed = false;
static bool ignoreTouch = false;  // until the touch that powered the board on lifts
static settings::Settings applied;
#ifdef UI_DEBUG
static uint32_t testWakeSeconds = 0;  // also wake from the next power off by timer
#endif

static void show() {
    tracker.draw();
    screen::present(lcd, frame);
}

static void wake() {
    lastActivityMs = millis();
    if (dimmed) {
        lcd.setBrightness(applied.brightness());
        dimmed = false;
    }
}

// Puts the current settings into effect.
static void applySettings() {
    applied = tracker.config();
    lcd.setBrightness(dimmed ? applied.dimBrightness() : applied.brightness());
    // Low power: slower processor and no hotspot. The board link keeps working.
    setCpuFrequencyMhz(applied.lowPower() ? LOW_POWER_MHZ : NORMAL_MHZ);
    if (applied.lowPower()) portal.stop();
    else portal.begin();
}

static void saveChangedSettings() {
    if (library.importing()) return;  // changing Wi-Fi now would break the download
    if (memcmp(&applied, &tracker.config(), sizeof(applied)) == 0) return;
    applySettings();
    store.saveSettings(applied);
    show();  // the Wi-Fi details may have changed
}

// Turns touch samples into taps, holds and swipes.
static void processTouch(bool touched, int x, int y) {
    static bool down = false;
    static bool consumed = false;  // this touch must not also count as a tap
    static bool waking = false;    // this touch only wakes the dimmed screen
    static bool moved = false;     // travelled too far to be a tap or a hold
    static int startX = 0, startY = 0;
    static uint32_t nextHoldMs = 0, lastSeenMs = 0;

    const uint32_t now = millis();
    if (touched) {
        if (!down) {
            down = true;
            waking = dimmed;
            consumed = waking;
            moved = false;
            startX = x;
            startY = y;
            nextHoldMs = now + HOLD_MS;
        }
        lastSeenMs = now;
        wake();
        if (waking) return;
        if (!consumed && tracker.swipe(startX, startY, x, y)) {
            consumed = true;
            show();
        }
        if (abs(x - startX) > DRIFT_PX || abs(y - startY) > DRIFT_PX) moved = true;
        if (!moved && static_cast<int32_t>(now - nextHoldMs) >= 0) {
            nextHoldMs = now + HOLD_MS;
            if (tracker.hold(startX, startY)) {
                consumed = true;
                show();
            }
        }
    } else if (down && now - lastSeenMs >= RELEASE_MS) {
        down = false;
        if (!consumed && !moved) {
            tracker.tap(startX, startY);
            show();
        }
    }
}

static void handleTouch() {
    int32_t x = 0, y = 0;
    bool touched = lcd.getTouch(&x, &y);
    if (touched) screen::toUi(lcd, x, y);
    if (ignoreTouch) {
        if (!touched) ignoreTouch = false;
        touched = false;
    }
#ifdef UI_DEBUG
    // Real touches are logged but ignored, so they can't disturb a scripted test.
    static bool wasTouched = false;
    if (touched && !wasTouched) {
        Serial.print("TOUCH ");
        Serial.print(static_cast<int>(x));
        Serial.print(' ');
        Serial.println(static_cast<int>(y));
    }
    wasTouched = touched;
#else
    processTouch(touched, x, y);
#endif
}

static int batteryMillivolts = 0;

// Smooths the readings, so the percentage doesn't flicker.
static void updateBattery() {
    const int reading = battery::readMillivolts();
    const bool jumped = abs(reading - batteryMillivolts) > 250;
    batteryMillivolts = !batteryMillivolts || jumped ? reading
                                                     : (batteryMillivolts * 7 + reading) / 8;
    // "USB" means a computer is connected; a plain charger can't be detected.
    if (tracker.setBattery(battery::percent(batteryMillivolts), board::onUsb())) show();
}

#ifdef UI_DEBUG
// Longer messages than one USB line can hold are passed in pieces.
static String incoming;
static String outgoing;
#endif

static storage::Snapshot snapshot() {
    storage::Snapshot s{};
    s.magic = storage::MAGIC;
    s.inGame = tracker.inGame();
    s.game = tracker.state();
    return s;
}

#ifdef UI_DEBUG
// Feeds a made-up finger movement through the same code as real touches.
static void simulateTouch(int x1, int y1, int x2, int y2, int ms) {
    const uint32_t start = millis();
    int t = 0;
    do {
        t = min<int>(millis() - start, ms);
        processTouch(true, x1 + (x2 - x1) * t / ms, y1 + (y2 - y1) * t / ms);
        delay(10);
    } while (t < ms);
    delay(RELEASE_MS + 10);
    processTouch(false, 0, 0);
}

// Serial commands for testing without touching the screen:
//   touch X1 Y1 X2 Y2 MS | dim | status | reboot | state
//   api TYPE PLAYER FROM SLOT VALUE GAMEID  (same as a phone's request)
//   link  (role, connection and found tables)
//   blob HEX (add to a long input) | req get|post PATH (input is the form body)
//   res OFFSET (the reply, in hex pieces) | arch URL (input is Archidekt JSON)
//   power  (screen, processor, Wi-Fi and last wake-up)
//   waketimer SECONDS  (the next power off also ends after this long)
//   row Y (one frame row, RGB565 big-endian)
static void handleSerial() {
    if (!Serial.available()) return;
    const String line = Serial.readStringUntil('\n');
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0, ms = 0, y = 0;
    if (sscanf(line.c_str(), "touch %d %d %d %d %d", &x1, &y1, &x2, &y2, &ms) == 5 && ms > 0) {
        simulateTouch(x1, y1, x2, y2, ms);
        Serial.println("OK");
    } else if (line == "state") {
        Serial.println(portal.stateJson());
    } else if (line == "clearblob") {
        incoming = "";
        Serial.println("OK");
    } else if (line.startsWith("blob ")) {
        for (int i = 5; i + 1 < static_cast<int>(line.length()); i += 2) {
            const char hex[3] = {line[i], line[i + 1], 0};
            incoming += static_cast<char>(strtol(hex, nullptr, 16));
        }
        Serial.println("OK");
    } else if (line.startsWith("req ")) {
        const bool post = line.startsWith("req post ");
        String path = line.substring(post ? 9 : 8);
        // Arguments come from the query string, or from the form body.
        String query = incoming;
        const int mark = path.indexOf('?');
        if (mark >= 0) {
            query = path.substring(mark + 1);
            path = path.substring(0, mark);
        }
        const web::Reply reply = portal.request(post, path, [&query](const char* name) {
            const String key = String(name) + "=";
            int at = 0;
            while (at < static_cast<int>(query.length())) {
                int end = query.indexOf('&', at);
                if (end < 0) end = query.length();
                if (query.substring(at, end).startsWith(key)) {
                    return WebServer::urlDecode(query.substring(at + key.length(), end));
                }
                at = end + 1;
            }
            return String();
        });
        incoming = "";
        outgoing = reply.body;
        show();
        Serial.printf("%d %u\n", reply.status, static_cast<unsigned>(outgoing.length()));
    } else if (sscanf(line.c_str(), "res %d", &y) == 1) {
        String hex;
        for (int i = y; i < y + 400 && i < static_cast<int>(outgoing.length()); i++) {
            hex += "0123456789abcdef"[static_cast<uint8_t>(outgoing[i]) >> 4];
            hex += "0123456789abcdef"[static_cast<uint8_t>(outgoing[i]) & 15];
        }
        Serial.println(hex);
    } else if (line.startsWith("arch ")) {
        // The same reading and converting that an import does, on supplied data.
        JsonDocument filter;
        decks::archidektFilter(filter);
        JsonDocument in(lib::PsramAllocator::instance());
        JsonDocument deck(lib::PsramAllocator::instance());
        const char* error = "Couldn't read the JSON";
        if (!deserializeJson(in, incoming.c_str(), incoming.length(),
                             DeserializationOption::Filter(filter))) {
            error = decks::fromArchidekt(in.as<JsonObjectConst>(), line.c_str() + 5, deck);
        }
        incoming = "";
        outgoing = "";
        if (error) outgoing = error;
        else serializeJson(deck, outgoing);
        Serial.printf("%d %u\n", error ? 400 : 200, static_cast<unsigned>(outgoing.length()));
    } else if (line == "batt") {
        Serial.printf("{\"mv\":%d,\"raw\":%d,\"pct\":%d,\"usb\":%d}\n", batteryMillivolts,
                      battery::readMillivolts(), tracker.batteryPercent(), tracker.onUsb());
    } else if (line == "shareprompt") {
        boardLink.debugShare();
        wake();
        show();
        Serial.println("OK");
    } else if (line == "sharetest") {
        // both sides of a Wi-Fi share, on this board: keys, secret, sealed login
        uint8_t a[65], h[65], sa[32], sh[32], sealed[64 + sharecrypto::OVERHEAD], back[64];
        const psa_key_id_t ka = sharecrypto::newPair(a), kh = sharecrypto::newPair(h);
        const bool agreed = ka && kh && sharecrypto::agree(ka, h, a, h, sa) &&
                            sharecrypto::agree(kh, a, a, h, sh) && !memcmp(sa, sh, 32);
        const char* login = "{\"s\":\"Vision \",\"p\":\"hunter2hunter2\"}";
        const bool sealedOk = agreed && sharecrypto::seal(sa, reinterpret_cast<const uint8_t*>(login),
                                                       strlen(login), sealed);
        const int n = sealedOk ? sharecrypto::open(sh, sealed, strlen(login) + sharecrypto::OVERHEAD, back) : -1;
        sealed[20] ^= 1;  // a changed byte must not open
        const bool same = n == static_cast<int>(strlen(login)) && !memcmp(back, login, n);
        const bool tampered = sealedOk && sharecrypto::open(sh, sealed, strlen(login) + sharecrypto::OVERHEAD, back) < 0;
        Serial.printf("share agreed=%d sealed=%d opened=%d same=%d tamperRefused=%d\n", agreed, sealedOk,
                      n, same, tampered);
    } else if (line == "ota" || line == "otainstall" || line == "heap") {
        // "ota" starts an update check; both report the result and the free memory.
        if (line == "ota") updater.check();
        if (line == "otainstall") updater.install();
        Serial.printf("ota=%d '%s' newest='%s' internal free=%u largest=%u lowest=%u\n",
                      static_cast<int>(updater.state()), updater.message(), updater.newest(),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                      static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    } else if (line == "wififorget") {
        portal.forgetHome();
        Serial.println("OK");
    } else if (line == "link") {
        const ui::LinkStatus& s = boardLink.status();
        Serial.printf("{\"role\":%d,\"connected\":%d,\"boards\":%d,\"me\":%u,"
                      "\"host\":%u,\"view\":%d,\"found\":[",
                      s.role, s.connected, s.boards, s.myId, s.hostId, tracker.view());
        for (int i = 0; i < s.foundCount; i++) Serial.printf(i ? ",%u" : "%u", s.found[i]);
        Serial.printf("],\"heap\":%u}\n", static_cast<unsigned>(ESP.getFreeHeap()));
    } else if (line.startsWith("api ")) {
        char type[12] = {};
        int p = 0, from = 0, slot = 0, value = 0;
        unsigned long id = 0;
        if (sscanf(line.c_str(), "api %11s %d %d %d %d %lu", type, &p, &from, &slot, &value,
                   &id) == 6 &&
            portal.command(type, p, from, slot, value, id)) {
            wake();
            show();
        }
        Serial.println(portal.stateJson());
    } else if (line == "tokens") {
        Serial.printf("{\"total\":%d,\"free\":%u}\n", tokenCatalog.total(),
                      static_cast<unsigned>(ESP.getFreeHeap()));
    } else if (sscanf(line.c_str(), "card %d", &y) == 1) {
        // Draws token number y as it would be printed; "cardrow" then reads it back.
        const bool ok = y >= 0 && y < tokenCatalog.total() &&
                        tokencard::render(cardPicture, tokenCatalog.entry(y));
        Serial.println(ok ? "OK" : "ERR");
    } else if (sscanf(line.c_str(), "cardrow %d", &y) == 1) {
        String hex;
        const uint8_t* bits = static_cast<const uint8_t*>(cardPicture.getBuffer());
        if (bits && y >= 0 && y < tokencard::HEIGHT) {
            for (int i = 0; i < tokencard::ROW_BYTES; i++) {
                const uint8_t b = bits[y * tokencard::ROW_BYTES + i];
                hex += "0123456789abcdef"[b >> 4];
                hex += "0123456789abcdef"[b & 15];
            }
        }
        Serial.println(hex);
    } else if (line == "sta") {
        Serial.printf("{\"status\":%d,\"ip\":\"%s\",\"ap\":\"%s\",\"ssid\":\"%s\",\"ch\":%d}\n",
                      static_cast<int>(WiFi.status()), WiFi.localIP().toString().c_str(),
                      WiFi.softAPIP().toString().c_str(), WiFi.SSID().c_str(), WiFi.channel());
    } else if (line == "power") {
        Serial.printf("{\"brightness\":%d,\"dimmed\":%d,\"mhz\":%u,\"wifi\":%d,"
                      "\"woke\":%d,\"stubRuns\":%u,\"wakeTaps\":%d,\"wakeAccepted\":%d,\"lineFree\":%d,"
                      "\"uptime\":%lu,\"choices\":[%d,%d,%d,%d,%d]}\n",
                      lcd.getBrightness(), dimmed, static_cast<unsigned>(getCpuFrequencyMhz()),
                      portal.running(),
                      static_cast<int>(esp_sleep_get_wakeup_cause()),
                      static_cast<unsigned>(power::stubRuns), power::wakeTaps, power::wakeAccepted,
                      power::wakeLineFree,
                      static_cast<unsigned long>(millis()), applied.choice[0], applied.choice[1],
                      applied.choice[2], applied.choice[3], applied.choice[4]);
    } else if (sscanf(line.c_str(), "waketimer %d", &y) == 1) {
        testWakeSeconds = y;
        Serial.println("OK");
    } else if (sscanf(line.c_str(), "idle %d", &y) == 1) {
        lastActivityMs = millis() - 1000UL * y;  // pretend nothing happened for a while
        Serial.println("OK");
    } else if (line == "dim") {
        lastActivityMs = millis() - applied.dimAfterMs();
        Serial.println("OK");
    } else if (line == "status") {
        // dimmed flag, then the saved-state bytes as a checksum for comparison
        const storage::Snapshot s = snapshot();
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&s);
        uint32_t sum = 2166136261u;
        for (size_t i = 0; i < sizeof(s); i++) sum = (sum ^ bytes[i]) * 16777619u;
        Serial.printf("%d %08lx\n", dimmed ? 1 : 0, static_cast<unsigned long>(sum));
    } else if (line == "reboot") {
        Serial.println("OK");
        Serial.flush();
        delay(100);
        ESP.restart();
    } else if (sscanf(line.c_str(), "row %d", &y) == 1 && y >= 0 && y < ui::SCREEN_H) {
        // One screen row as hex. Small replies, so the host can retry a bad one.
        const uint8_t* data =
            static_cast<const uint8_t*>(frame.getBuffer()) + y * ui::SCREEN_W * 2;
        String hex;
        hex.reserve(ui::SCREEN_W * 4);
        for (int i = 0; i < ui::SCREEN_W * 2; i++) {
            hex += "0123456789abcdef"[data[i] >> 4];
            hex += "0123456789abcdef"[data[i] & 15];
        }
        Serial.println(hex);
    }
}
#endif

// Saves everything and goes into deep sleep.
// Saves everything, ready for the board to restart with a new program.
static void saveBeforeRestart() {
    store.saveSettings(tracker.config());
    store.flush(snapshot());
    library.flushJournal(tracker.log());
    boardLink.shutdown();
}

static void powerOff() {
    show();  // the "powering off" message
    store.saveSettings(tracker.config());
    store.flush(snapshot());
    library.flushJournal(tracker.log());
    lcd.setBrightness(applied.brightness());
    const uint32_t shownAt = millis();
    // Wait for the finger to lift, or it would wake the board straight away.
    uint32_t idleSince = millis();
    while (millis() - shownAt < POWER_OFF_DELAY_MS || millis() - idleSince < 300) {
        int32_t x, y;
        if (lcd.getTouch(&x, &y)) idleSince = millis();
        if (millis() - shownAt > 15000) break;
        delay(10);
    }
    boardLink.shutdown();
    portal.stop();
    lcd.setBrightness(0);
    lcd.getPanel()->setSleep(true);
    for (int i = 0; i < 200 && !power::touchIdle(); i++) delay(10);
#ifdef UI_DEBUG
    Serial.println("SLEEPING");
    Serial.flush();
    delay(100);
    power::deepSleep(tracker.config().wakeByTaps(), tracker.config().wakeByButton(), testWakeSeconds);
#else
    power::deepSleep(tracker.config().wakeByTaps(), tracker.config().wakeByButton());
#endif
}

// Resistive touch has to be matched to the screen once, by tapping marks in the corners.
// The result is kept. Holding the screen while the board starts does it again.
static void setUpTouch() {
    Preferences prefs;
    prefs.begin("touch", false);
    uint16_t data[8] = {};
    bool known = prefs.getBytes("cal", data, sizeof(data)) == sizeof(data);
    lcd.setBrightness(200);
    if (known) {
        lcd.setTouchCalibrate(data);
        int32_t x, y;
        const uint32_t start = millis();
        while (!ignoreTouch && millis() - start < 2000 && lcd.getTouch(&x, &y)) delay(20);
        if (!ignoreTouch && millis() - start >= 2000) known = false;
    }
    if (!known) {
        lcd.fillScreen(TFT_BLACK);
        lcd.setTextDatum(lgfx::middle_center);
        lcd.setFont(&fonts::FreeSans12pt7b);
        lcd.setTextColor(TFT_WHITE);
        lcd.drawString("Touch the tip of each arrow", lcd.width() / 2, lcd.height() / 2);
        int32_t x, y;
        while (lcd.getTouch(&x, &y)) delay(20);  // a held finger must lift first
        lcd.calibrateTouch(data, TFT_YELLOW, TFT_BLACK, 24);
        prefs.putBytes("cal", data, sizeof(data));
        lcd.fillScreen(TFT_BLACK);
    }
    prefs.end();
}

void setup() {
    ignoreTouch = power::wake();
    Serial.begin(115200);
    lcd.init();
    lcd.setRotation(1);  // landscape
    if (board::CALIBRATE_TOUCH) setUpTouch();
    lcd.setBrightness(0);  // until the first screen is drawn
    store.begin();
    tracker.setConfig(store.loadSettings());
    applied = tracker.config();

    frame.setPsram(true);
    frame.setColorDepth(16);
    if (!frame.createSprite(ui::SCREEN_W, ui::SCREEN_H)) {
        lcd.drawString("Out of memory", 10, 10);
        while (true) delay(1000);
    }
    library.begin();
    tracker.setArchive(&library);
    // The text ends with a zero byte that isn't part of the list.
    if (tokenCatalog.load(TOKENS_TSV, TOKENS_TSV_END - TOKENS_TSV - 1)) {
        tracker.setTokens(&tokenCatalog);
    }
    tracker.setHomeNetwork(&portal);
    tracker.setUpdater(&updater);
    portal.onUpdate(
        [](int percent) {
            tracker.showUpdateProgress(percent);
            wake();
            show();
        },
        saveBeforeRestart);
    storage::Snapshot saved{};
    if (store.load(saved) && saved.inGame) tracker.resume(saved.game);
    static journal::Journal savedLog;  // too big for the stack
    if (library.loadJournal(savedLog)) tracker.restoreLog(savedLog);
    updateBattery();
    applySettings();  // starts the hotspot unless in low power mode
    tracker.setLink(&boardLink);
    boardLink.setHomeNetwork(&portal);
    boardLink.begin();
    show();
    lastActivityMs = millis();
}

void loop() {
    proveProgram();
    handleTouch();
#ifdef UI_DEBUG
    handleSerial();
#endif
    if (tracker.tick(millis())) {
        wake();
        show();
    }
    // The turn timer redraws by itself, without counting as someone using the board; running
    // out of time does light the screen.
    const int clock = tracker.clockTick(millis());
    if (clock == 2) wake();
    if (clock && !dimmed) show();
    saveChangedSettings();
    const uint32_t idleMs = millis() - lastActivityMs;
    if (!dimmed && applied.dimAfterMs() && idleMs >= applied.dimAfterMs()) {
        lcd.setBrightness(applied.dimBrightness());
        dimmed = true;
    }
    if (applied.autoOffMs() && idleMs >= applied.autoOffMs() && !library.importing()) {
        tracker.requestPowerOff();
    }
    if (tracker.powerOffRequested()) powerOff();
    if (updater.restartPending()) {  // an update from GitHub is in place
        show();
        delay(1500);
        saveBeforeRestart();
        ESP.restart();
    }
    if (portal.handle()) {  // a phone changed something
        wake();
        show();
    }
    const net::Link::Change linked = boardLink.handle();
    if (linked != net::Link::Nothing) {
        if (linked == net::Link::GameChanged) wake();
        show();
    }
    store.update(snapshot(), millis());
    library.updateJournal(tracker.log(), millis());
    if (library.handle()) show();  // an import finished

    static uint32_t lastSecondMs = 0, secondsSinceBattery = 0;
    if (millis() - lastSecondMs >= 1000) {
        lastSecondMs += 1000;
        if (millis() - lastSecondMs >= 1000) lastSecondMs = millis();
        tracker.countPlayTime(1);
        if (++secondsSinceBattery >= 5) {
            secondsSinceBattery = 0;
            updateBattery();
        }
    }
    delay(5);
}
