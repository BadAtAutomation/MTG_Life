// MTG Life gateway: a headless ESP32-C6 that knows the home Wi-Fi login and hands it to
// life trackers over Bluetooth, so they can link tables over Wi-Fi without anyone typing.
//
// First start: join the Wi-Fi called "MTG-Life-Gateway-XXXX" (open), pick your home network
// and type its password on the page that opens. After that the gateway joins your home
// network by itself, and the setup hotspot stays off. To change the network later, hold the
// BOOT button for 3 seconds and the hotspot comes back.
//
// The setup page also shows the gateway's key (like ABCDE-FGHJK). Type it into each tracker once
// (Wi-Fi screen, KEY). The Wi-Fi login goes out over Bluetooth sealed with that key, so only
// trackers that know it can read it.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "../src/gwcrypto.h"

namespace {

const char* const SERVICE_UUID = "7b1e0010-5c2a-4f6e-9a3d-4d54474c4946";
const char* const LOGIN_UUID = "7b1e0011-5c2a-4f6e-9a3d-4d54474c4946";

constexpr uint32_t HOLD_MS = 3000;
constexpr uint32_t JOIN_TIMEOUT_MS = 20000;
constexpr uint32_t SETUP_AFTER_LOST_MS = 90000;  // hotspot comes back if home Wi-Fi stays away

const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>MTG Life gateway</title>
<style>
body{font-family:system-ui,sans-serif;background:#10131a;color:#eee;margin:0;padding:16px;max-width:460px}
h1{font-size:20px}button,input,select{font-size:16px;padding:10px;margin:6px 0;width:100%;
box-sizing:border-box;border-radius:8px;border:1px solid #445;background:#1c2230;color:#eee}
button{background:#2a6df4;border:0;font-weight:600}#msg{margin-top:12px;min-height:3em}
small{color:#9aa}
</style></head><body>
<h1>MTG Life gateway</h1>
<p>Pick your home Wi-Fi. Life trackers nearby then get its login from this gateway by
Bluetooth.</p>
<select id="net"><option value="">Looking for networks...</option></select>
<input id="own" placeholder="Network name" style="display:none" autocomplete="off">
<input id="pw" type="password" placeholder="Wi-Fi password (empty if open)" autocomplete="off">
<label style="display:block;margin:4px 0"><input id="show" type="checkbox" style="width:auto;margin-right:8px">Show password</label>
<button id="go">Save and connect</button>
<div id="msg"></div><small id="now"></small>
<hr style="border-color:#334;margin:18px 0">
<p>Key for your trackers: <b id="key" style="font-size:20px;letter-spacing:1px">...</b></p>
<small>Type it on each tracker (Wi-Fi screen, KEY). Without it a tracker can't read the Wi-Fi login.</small>
<button id="newkey" style="background:#445;margin-top:10px">Make a new key</button>
<script>
const $=id=>document.getElementById(id);
async function scan(){
  try{const r=await (await fetch('/scan')).json();
    if(r.busy){setTimeout(scan,1500);return}
    const sel=$('net');sel.innerHTML='';
    r.nets.forEach(n=>{const o=document.createElement('option');o.value=n;o.textContent=n.replace(/ /g,' ');sel.appendChild(o)});
    const o=document.createElement('option');o.value='';o.textContent='Type the name myself...';sel.appendChild(o);
    if(r.nets.length)sel.value=r.nets[0];else sel.value='';
    pick();
  }catch(e){setTimeout(scan,2000)}
}
async function status(){
  try{const s=await (await fetch('/status')).json();
    if(s.key)$('key').textContent=s.key;
    $('now').textContent=s.saved?('Saved: '+s.saved+' - '+s.state+(s.ip?' ('+s.ip+')':'')):'No network saved yet.';
    if(s.state=='connected'&&window.waiting){$('msg').textContent='Connected. Trackers will pick it up over Bluetooth.';window.waiting=false}
    else if(s.state=='failed'&&window.waiting){$('msg').textContent='Could not join. Check the password, and that the network is in range of the gateway.';window.waiting=false}
  }catch(e){}
  setTimeout(status,1500);
}
$('go').onclick=async()=>{
  const name=$('net').value==''?$('own').value:$('net').value;
  if(!name){$('msg').textContent='Choose a network first.';return}
  const b=new URLSearchParams({ssid:name,password:$('pw').value});
  const r=await fetch('/save',{method:'POST',body:b});
  $('msg').textContent=r.ok?'Connecting... this page will lose the gateway for a moment. If its Wi-Fi disappears for good, it worked. If it comes back, it failed: rejoin it and check the password.':'That did not work: '+await r.text();window.waiting=r.ok;
};
$('newkey').onclick=async()=>{
  if(!confirm('Trackers will need the new key typed in again. Make a new key?'))return;
  await fetch('/newkey',{method:'POST'});
};
$('show').onchange=()=>{$('pw').type=$('show').checked?'text':'password'};
function pick(){$('own').style.display=$('net').value==''?'block':'none'}
$('net').onchange=pick;
scan();status();
</script></body></html>)HTML";

Preferences prefs;
WebServer server(80);
DNSServer dns;
NimBLECharacteristic* login = nullptr;

String savedSsid, savedPass;
char gatewayKey[gwcrypto::KEY_CHARS + 1] = "";
uint8_t secret[32];
bool sealWithKey = false;
enum class State { NoNetwork, Joining, Connected, Failed } state = State::NoNetwork;
bool hotspotOn = false;
bool trying = false;          // joining a network that isn't saved yet
String trySsid, tryPass;
uint32_t joinStartedMs = 0, lostSinceMs = 0, pressedMs = 0;
String lastLogin;
volatile bool online = false;  // from Wi-Fi events: asking the driver every loop upsets joining
bool pendingJoin = false;  // a new network was chosen; the hotspot goes off first
uint32_t pendingAtMs = 0;

String gatewayName() {
    char name[28];
    snprintf(name, sizeof(name), "MTG-Life-Gateway-%04X",
             static_cast<unsigned>((ESP.getEfuseMac() >> 32) & 0xFFFF));
    return name;
}

// The key trackers need to read the login. Made once, then kept.
void loadKey() {
    String saved = prefs.getString("key", "");
    if (!gwcrypto::normalize(saved.c_str(), gatewayKey)) {
        gwcrypto::makeKey(gatewayKey);
        prefs.putString("key", gatewayKey);
    }
    gwcrypto::derive(gatewayKey, secret);
    lastLogin = "";  // sealed afresh with the new key
    Serial.printf("Gateway key: %s\n", gwcrypto::show(gatewayKey).c_str());
}

// What trackers read: only a login that is known to work, sealed with the gateway's key.
void publishLogin() {
    String text;
    if (state == State::Connected && savedSsid.length()) {
        JsonDocument doc;
        doc["s"] = savedSsid;
        doc["p"] = savedPass;
        serializeJson(doc, text);
    }
    if (text == lastLogin) return;
    lastLogin = text;
    if (login) {
        if (text.length() && text.length() < 200) {
            uint8_t sealed[200 + gwcrypto::OVERHEAD];
            if (gwcrypto::seal(secret, reinterpret_cast<const uint8_t*>(text.c_str()), text.length(),
                               sealed)) {
                login->setValue(sealed, text.length() + gwcrypto::OVERHEAD);
            }
        } else {
            login->setValue(nullptr, 0);
        }
    }
    Serial.println(text.length() ? "Login ready for trackers" : "Login withdrawn");
}

void startHotspot() {
#ifdef NO_AP
    return;
#endif
    if (hotspotOn) return;
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(gatewayName().c_str());  // open, so a phone can reach the setup page
    dns.start(53, "*", WiFi.softAPIP());
    hotspotOn = true;
    Serial.printf("Setup hotspot %s at %s\n", gatewayName().c_str(),
                  WiFi.softAPIP().toString().c_str());
}

void stopHotspot() {
    if (!hotspotOn) return;
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    hotspotOn = false;
    Serial.println("Setup hotspot off");
}

void join(const String& ssid, const String& pass) {
    Serial.printf("[%lu] Joining \"%s\" (%u chars), password %u chars\n", static_cast<unsigned long>(millis()), ssid.c_str(), ssid.length(),
                  pass.length());
    // Start the radio afresh so nothing left over from the hotspot gets in the way.
    WiFi.mode(WIFI_OFF);
    delay(300);
    WiFi.mode(hotspotOn ? WIFI_AP_STA : WIFI_STA);
    const wl_status_t began = WiFi.begin(ssid.c_str(), pass.length() ? pass.c_str() : nullptr);
    Serial.printf("  begin returned %d\n", static_cast<int>(began));
    state = State::Joining;
    joinStartedMs = millis();
}

const char* stateName() {
    switch (state) {
        case State::NoNetwork: return "none";
        case State::Joining: return "joining";
        case State::Connected: return "connected";
        default: return "failed";
    }
}

void setUpServer() {
    server.on("/", HTTP_GET, []() {
        server.sendHeader("Cache-Control", "no-cache");
        server.send_P(200, "text/html; charset=utf-8", PAGE);
    });
    server.on("/scan", HTTP_GET, []() {
        static uint32_t scanStartedMs = 0;
        const int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_FAILED) {
            scanStartedMs = millis();
            const int started = WiFi.scanNetworks(true);
            Serial.printf("Scan started (%d)\n", started);
            server.send(200, "application/json", "{\"busy\":true}");
        } else if (n == WIFI_SCAN_RUNNING) {
            if (millis() - scanStartedMs > 8000) {  // stuck: start over
                WiFi.scanDelete();
                scanStartedMs = millis();
                WiFi.scanNetworks(true);
                Serial.println("Scan restarted");
            }
            server.send(200, "application/json", "{\"busy\":true}");
        } else {
            Serial.printf("Scan found %d networks\n", n);
            JsonDocument doc;
            JsonArray nets = doc["nets"].to<JsonArray>();
            for (int i = 0; i < n; i++) {
                const String name = WiFi.SSID(i);
                bool dup = !name.length();
                for (JsonVariant v : nets) dup = dup || name == v.as<String>();
                if (!dup) nets.add(name);
            }
            WiFi.scanDelete();
            String out;
            serializeJson(doc, out);
            server.send(200, "application/json", out);
        }
    });
    server.on("/status", HTTP_GET, []() {
        JsonDocument doc;
        doc["saved"] = trying ? trySsid : savedSsid;
        doc["state"] = stateName();
        doc["key"] = hotspotOn ? gwcrypto::show(gatewayKey) : String("");
        doc["ip"] = state == State::Connected ? WiFi.localIP().toString() : String("");
        String out;
        serializeJson(doc, out);
        server.send(200, "application/json", out);
    });
    server.on("/save", HTTP_POST, []() {
        Serial.printf("Save asked: \"%s\"\n", server.arg("ssid").c_str());
        const String ssid = server.arg("ssid"), pass = server.arg("password");
        if (!ssid.length() || ssid.length() > 32 || pass.length() > 63 ||
            (pass.length() && pass.length() < 8)) {
            server.send(400, "text/plain", "Name or password length is not valid");
            return;
        }
        trying = true;
        trySsid = ssid;
        tryPass = pass;
        state = State::Joining;
        // Joining works best with the hotspot off, so answer first and then switch.
        pendingJoin = true;
        pendingAtMs = millis();
        server.send(200, "text/plain", "ok");
    });
    server.on("/newkey", HTTP_POST, []() {
        if (!hotspotOn) {
            server.send(403, "text/plain", "Hold BOOT for 3 seconds first");
            return;
        }
        gwcrypto::makeKey(gatewayKey);
        prefs.putString("key", gatewayKey);
        gwcrypto::derive(gatewayKey, secret);
        lastLogin = "";
        Serial.printf("New gateway key: %s\n", gwcrypto::show(gatewayKey).c_str());
        server.send(200, "text/plain", "ok");
    });
    // Any other address opens the setup page, so phones show it as a sign-in page.
    server.onNotFound([]() {
        server.sendHeader("Location", "http://192.168.4.1/");
        server.send(302, "text/plain", "");
    });
    server.begin();
}

void setUpBluetooth() {
    NimBLEDevice::init(gatewayName().c_str());
    // The login is sealed with the gateway's key, so the link itself needs no pairing.
    NimBLEServer* ble = NimBLEDevice::createServer();
    NimBLEService* service = ble->createService(SERVICE_UUID);
    login = service->createCharacteristic(LOGIN_UUID,
                                          NIMBLE_PROPERTY::READ);
    service->start();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(SERVICE_UUID);
    adv->enableScanResponse(true);
    adv->setName(gatewayName().c_str());
    adv->start();
}

}  // namespace

void setup() {
    Serial.begin(115200);
    pinMode(BOOT_PIN, INPUT_PULLUP);
    prefs.begin("gateway", false);
    savedSsid = prefs.getString("ssid", "");
    savedPass = prefs.getString("pass", "");
    loadKey();

    // Seeed XIAO ESP32-C6: GPIO3 low turns the antenna switch on, GPIO14 low picks the
    // built-in antenna (high would pick the plug-in one).
    pinMode(3, OUTPUT);
    digitalWrite(3, LOW);
    pinMode(14, OUTPUT);
    digitalWrite(14, LOW);
    delay(100);
    // persistent left at its default
    WiFi.mode(WIFI_STA);
    // auto-reconnect left at its default
    WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
        Serial.printf("Wi-Fi disconnected, reason %d\n", info.wifi_sta_disconnected.reason);
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.onEvent([](arduino_event_id_t id, arduino_event_info_t) {
        if (id == ARDUINO_EVENT_WIFI_STA_GOT_IP) online = true;
        if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED || id == ARDUINO_EVENT_WIFI_STA_STOP ||
            id == ARDUINO_EVENT_WIFI_STA_LOST_IP) {
            online = false;
        }
        Serial.printf("[%lu] Wi-Fi event %d (%s)\n", static_cast<unsigned long>(millis()), static_cast<int>(id), WiFi.eventName(id));
    });
#ifndef NO_SERVER
    setUpServer();
#endif
#ifndef NO_BLE
    setUpBluetooth();
#endif
    if (savedSsid.length()) {
        join(savedSsid, savedPass);
    } else {
        startHotspot();
    }
    Serial.printf("Gateway %s started\n", gatewayName().c_str());
}

void loop() {
    uint32_t now = millis();
    if (hotspotOn) dns.processNextRequest();
#ifndef NO_SERVER
    server.handleClient();
#endif

    // BOOT held: bring the setup hotspot back.
    if (digitalRead(BOOT_PIN) == LOW) {
        if (!pressedMs) pressedMs = now;
        if (now - pressedMs > HOLD_MS && !hotspotOn) startHotspot();
    } else {
        pressedMs = 0;
    }

    // For testing from a computer: "join name|password" over USB.
    if (Serial.available()) {
        const String line = Serial.readStringUntil(10);
        const int bar = line.indexOf('|');
        if (line.startsWith("forget")) {
            prefs.clear();
            prefs.putString("key", gatewayKey);  // the key stays: only the network is forgotten
            savedSsid = "";
            savedPass = "";
            trying = false;
            WiFi.disconnect(true, true);  // also drops what the Wi-Fi code remembered
            state = State::NoNetwork;
            Serial.println("Forgot the saved network");
        }
        if (line.startsWith("join ") && bar > 5) {
            trySsid = line.substring(5, bar);
            tryPass = line.substring(bar + 1);
            tryPass.trim();
            trying = true;
            state = State::Joining;
            pendingJoin = true;
            pendingAtMs = 0;
        }
    }
    if (pendingJoin && now - pendingAtMs > 1000) {
        pendingJoin = false;
        stopHotspot();
        join(trySsid, tryPass);
    }

#ifdef MINLOOP
    delay(5);
    return;
#endif
    now = millis();  // joining takes a while, so the time taken at the top is stale
    const bool up = online;
    if (state == State::Joining && !pendingJoin) {
        if (up) {
            state = State::Connected;
            if (trying) {  // it works, so keep it
                savedSsid = trySsid;
                savedPass = tryPass;
                prefs.putString("ssid", savedSsid);
                prefs.putString("pass", savedPass);
                trying = false;
            }
            Serial.printf("Joined %s at %s\n", savedSsid.c_str(), WiFi.localIP().toString().c_str());
        } else if (static_cast<int32_t>(now - joinStartedMs) > static_cast<int32_t>(JOIN_TIMEOUT_MS)) {
            Serial.printf("Join timed out, status %d\n", static_cast<int>(WiFi.status()));
            const bool wasNew = trying;
            trying = false;
            state = State::Failed;
            if (wasNew) startHotspot();  // so the owner can see it failed and try again
            if (wasNew && savedSsid.length()) join(savedSsid, savedPass);  // back to the old one
            lostSinceMs = now;
        }
    } else if (state == State::Connected && !up) {
        state = State::Joining;  // dropped; the stack reconnects by itself
        joinStartedMs = now;
        lostSinceMs = now;
    } else if (state == State::Failed && savedSsid.length() && now - joinStartedMs > 30000) {
        join(savedSsid, savedPass);  // try again now and then
    }

    // Home Wi-Fi gone for a long time? Let the owner fix it from a phone.
    if (state == State::Connected) {
        lostSinceMs = now;
        if (hotspotOn && !trying && WiFi.softAPgetStationNum() == 0) stopHotspot();
    } else if (!hotspotOn && lostSinceMs && now - lostSinceMs > SETUP_AFTER_LOST_MS) {
        startHotspot();
    }
    if (state == State::NoNetwork) startHotspot();

    publishLogin();
#ifndef NO_BLE
    // Starting the Wi-Fi again can stop Bluetooth advertising, so make sure it is on.
    static uint32_t advCheckMs = 0;
    if (now - advCheckMs > 2000) {
        advCheckMs = now;
        NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
        if (!adv->isAdvertising() && adv->start()) Serial.println("Bluetooth advertising restarted");
    }
#endif
    delay(5);
}
