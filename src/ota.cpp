#include "ota.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Updater_Signing.h>

#include "board.h"
#include "update_key.h"

namespace ota {
namespace {

// Where new versions are published.
const char* const LATEST_URL = "https://api.github.com/repos/BadAtAutomation/MTG_Life/releases/latest";
// The file in each release that holds just the program (not the one for first installs).
#ifdef OTA_DRY_RUN
const char* const ASSET = "mtg-life.bin";  // a test: download an old release, never switch to it
#else
const char* const ASSET = BOARD_UPDATE_FILE;  // each board has its own
#endif

volatile bool working = false;

// "v1.2.3" -> 1, 2, 3. Anything after the numbers is ignored.
void parts(const char* text, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    if (*text == 'v' || *text == 'V') text++;
    for (int i = 0; i < 3 && *text; i++) {
        out[i] = atoi(text);
        while (*text && *text != '.') text++;
        if (*text == '.') text++;
    }
}

}  // namespace

bool beginUpdate(size_t size) {
#ifndef ALLOW_UNSIGNED_UPDATES
    static UpdaterECDSAVerifier verifier(reinterpret_cast<const uint8_t*>(UPDATE_PUBLIC_KEY),
                                         sizeof(UPDATE_PUBLIC_KEY), HASH_SHA256);
    if (!Update.installSignature(&verifier)) return false;
#endif
    return Update.begin(size);
}

const char* updateError() {
    if (Update.getError() == UPDATE_ERROR_SIGN) return "not signed by the project";
    return Update.errorString();
}

bool busy() { return working; }

bool setBusy(bool on) {
    if (on && working) return false;
    working = on;
    return true;
}

bool newer(const char* candidate, const char* current) {
    int a[3], b[3];
    parts(candidate, a);
    // A development build has no number: any release counts as newer.
    if (!isdigit(static_cast<unsigned char>(*current)) && *current != 'v') {
        b[0] = b[1] = b[2] = 0;
    } else {
        parts(current, b);
    }
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

void Service::note(const char* text) { snprintf(_message, sizeof(_message), "%s", text); }

void Service::fail(const char* text) {
    snprintf(_message, sizeof(_message), "%s", text);
    set(Failed);
}

void Service::check() {
    if (_state == Checking || _state == Installing) return;
    _installing = false;
    if (!setBusy(true)) return;
    set(Checking);
    xTaskCreate(run, "mtgota", 12288, this, 1, nullptr);
}

void Service::install() {
    if (_state != Available) return;
    _installing = true;
    if (!setBusy(true)) return;
    _percent = 0;
    set(Installing);
    xTaskCreate(run, "mtgota", 12288, this, 1, nullptr);
}

void Service::run(void* self) {
    static_cast<Service*>(self)->work();
    setBusy(false);
    vTaskDelete(nullptr);
}

void Service::work() {
    if (!_net || _net->homeState() != ui::HomeNetwork::Connected) {
        fail("Join your home Wi-Fi first");
        return;
    }
    if (_installing) installRelease();
    else checkRelease();
}

// Asks GitHub for the newest release. Returns false (with `error` set) if it did not work.
void Service::checkRelease() {
    // A busy network now and then drops the first try, so there are two.
    for (int attempt = 0; attempt < 2; attempt++) {
        if (checkOnce()) return;
        delay(1500);
    }
    set(Failed);
}

bool Service::checkOnce() {
    WiFiClientSecure client;
    client.useBuiltinCACertBundle();  // checks the server really is GitHub
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(15000);
    http.setUserAgent("MTG-Life-Tracker");
    if (!http.begin(client, LATEST_URL)) {
        note("Could not start the request");
        return false;
    }
    http.addHeader("Accept", "application/vnd.github+json");
    const int code = http.GET();
    if (code == 404) {
        http.end();
        note("No release published yet");
        return false;
    }
    if (code != 200) {
        http.end();
        char text[40];
        snprintf(text, sizeof(text), code > 0 ? "GitHub answered %d" : "No answer (%d)", code);
        note(text);
        return false;
    }
    JsonDocument filter;
    filter["tag_name"] = true;
    JsonObject asset = filter["assets"][0].to<JsonObject>();
    asset["name"] = true;
    asset["browser_download_url"] = true;
    asset["size"] = true;
    // Read the whole answer first: parsing straight from a slow secure stream can stall.
    const String body = http.getString();
    http.end();
    JsonDocument doc;
    const DeserializationError error =
        deserializeJson(doc, body, DeserializationOption::Filter(filter));
    if (error) {
        char text[48];
        snprintf(text, sizeof(text), "Bad answer: %s (%u bytes)", error.c_str(),
                 static_cast<unsigned>(body.length()));
        note(text);
        return false;
    }
    const char* tag = doc["tag_name"] | "";
    const char* url = nullptr;
    uint32_t size = 0;
    for (JsonObject a : doc["assets"].as<JsonArray>()) {
        if (strcmp(a["name"] | "", ASSET) == 0) {
            url = a["browser_download_url"] | static_cast<const char*>(nullptr);
            size = a["size"] | 0u;
        }
    }
    if (!*tag) {
        note("The release has no version");
        return false;
    }
    snprintf(_newest, sizeof(_newest), "%s", tag[0] == 'v' ? tag + 1 : tag);
#ifndef OTA_DRY_RUN
    if (!newer(tag, VERSION)) {
        set(UpToDate);
        return true;
    }
#endif
    if (!url || strlen(url) >= sizeof(_url)) {
        note("That release has no update file");
        return false;
    }
    snprintf(_url, sizeof(_url), "%s", url);
    _size = size;
    set(Available);
    return true;
}

void Service::installRelease() {
    WiFiClientSecure client;
    client.useBuiltinCACertBundle();
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(20000);
    http.setUserAgent("MTG-Life-Tracker");
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);  // downloads are served elsewhere
    if (!http.begin(client, _url)) {
        fail("Could not start the download");
        return;
    }
    const int code = http.GET();
    const int length = http.getSize();
    if (code != 200 || length <= 0) {
        http.end();
        fail("The download did not start");
        return;
    }
    if (!beginUpdate(length)) {
        http.end();
        fail("Not enough room for it");
        return;
    }
    WiFiClient* stream = http.getStreamPtr();
    uint8_t buffer[1024];
    int total = 0;
    uint32_t lastData = millis();
    while (total < length) {
        const size_t ready = stream->available();
        if (!ready) {
            if (millis() - lastData > 20000 || !http.connected()) break;
            delay(5);
            continue;
        }
        const int got = stream->readBytes(buffer, min(ready, sizeof(buffer)));
        if (got <= 0) continue;
        lastData = millis();
        if (Update.write(buffer, got) != static_cast<size_t>(got)) {
            Update.abort();
            http.end();
            fail("Writing failed");
            return;
        }
        total += got;
        const int percent = static_cast<int>(static_cast<int64_t>(total) * 100 / length);
        if (percent != _percent) {
            _percent = percent;
            _revision++;
        }
    }
    http.end();
    if (total != length) {
        Update.abort();
        fail("The download was cut short");
        return;
    }
#ifdef OTA_DRY_RUN
    Update.abort();  // everything arrived; leave the running program alone
    snprintf(_message, sizeof(_message), "Dry run: %d bytes ok", total);
    set(Failed);
    return;
#endif
    if (!Update.end(true)) {
        fail(Update.getError() == UPDATE_ERROR_SIGN ? "Not signed by the project"
                                                    : "That file is not a valid update");
        return;
    }
    set(Done);
}

}  // namespace ota
