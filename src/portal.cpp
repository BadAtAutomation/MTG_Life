#include "portal.h"

#include "decks.h"
#include "ota.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <sys/time.h>

#include "board.h"

// web/index.html, built into the firmware (see platformio.ini).
extern const char INDEX_HTML[] asm("_binary_web_index_html_start");

namespace web {
namespace {

// The page that sends a new firmware file to the board.
const char UPDATE_HTML[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Update firmware</title>
<style>
body{font-family:system-ui,sans-serif;background:#10131a;color:#eee;margin:0;padding:16px;max-width:460px}
h1{font-size:20px}input,button{font-size:16px;padding:10px;margin:6px 0;width:100%;box-sizing:border-box;
border-radius:8px;border:1px solid #445;background:#1c2230;color:#eee}
button{background:#2a6df4;border:0;font-weight:600}progress{width:100%;height:18px}
#msg{margin-top:12px;min-height:3em}small{color:#9aa}a{color:#8ab4ff}
</style></head><body>
<h1>Update firmware</h1>
<p>Pick the update file (<b>)HTML" BOARD_UPDATE_FILE R"HTML(</b>) from the project's releases page, then send it.
The board restarts by itself afterwards.</p>
<input id="file" type="file" accept=".bin">
<button id="go">Send the update</button>
<progress id="bar" max="100" value="0" hidden></progress>
<div id="msg"></div>
<small>Installed version: <span id="ver">...</span> &middot; <a href="/">Back</a></small>
<script>
const $=id=>document.getElementById(id);
fetch('/state').then(r=>r.json()).then(s=>{$('ver').textContent=s.version||'unknown'}).catch(()=>{});
$('go').onclick=()=>{
  const f=$('file').files[0];
  if(!f){$('msg').textContent='Choose the file first.';return}
  if(!/\.bin$/i.test(f.name)){$('msg').textContent='That is not a .bin file.';return}
  const x=new XMLHttpRequest();
  x.open('POST','/update?size='+f.size);
  $('bar').hidden=false;$('go').disabled=true;
  x.upload.onprogress=e=>{if(e.lengthComputable)$('bar').value=e.loaded*100/e.total};
  x.onload=()=>{$('msg').textContent=x.status==200?'Done. The board is restarting; this page works again in about 20 seconds.':'Failed: '+x.responseText;$('go').disabled=false};
  x.onerror=()=>{$('msg').textContent='The connection dropped. If the board restarted, the update worked.';$('go').disabled=false};
  const d=new FormData();d.append('firmware',f,f.name);x.send(d);
};
</script></body></html>)HTML";

constexpr int MAX_PHONES = 8;

// Made up once per board and then kept, so phones can remember the network.
String hotspotPassword() {
    Preferences prefs;
    prefs.begin("mtgwifi", false);
    String password = prefs.getString("password", "");
    if (password.length() < 8) {
        password = "";
        for (int i = 0; i < 8; i++) password += static_cast<char>('0' + esp_random() % 10);
        prefs.putString("password", password);
    }
    prefs.end();
    return password;
}

}  // namespace

bool Portal::begin() {
    if (_running) return true;
    if (!_setUp) {
        if (!setUp()) return false;
    } else if (esp_wifi_start() != ESP_OK) {
        return false;
    }
    // Answering every name with our address lets phones open the page as the
    // network's sign-in page.
    _dns.start(53, "*", WiFi.softAPIP());
    _server.begin();
    _tracker.setNetwork(_ssid, _password, _address);
    _running = true;
    applyHome();
    return true;
}

// The one-time part: network name, password and web addresses.
bool Portal::setUp() {
    // The radio must be on before the password is made, for good random numbers.
    if (!WiFi.mode(WIFI_AP)) return false;
    char ssid[20];
    snprintf(ssid, sizeof(ssid), "MTG-Life-%04X",
             static_cast<unsigned>((ESP.getEfuseMac() >> 32) & 0xFFFF));
    _ssid = ssid;
    _password = hotspotPassword();
    if (!WiFi.softAP(ssid, _password.c_str(), 1, 0, MAX_PHONES)) return false;
    _address = WiFi.softAPIP().toString();

    _server.on("/update", HTTP_GET, [this]() {
        _server.sendHeader("Cache-Control", "no-cache");
        _server.send_P(200, "text/html; charset=utf-8", UPDATE_HTML);
    });
    _server.on("/update", HTTP_POST,
               [this]() {
                   _server.send(_updateOk ? 200 : 500, "text/plain",
                                _updateOk ? "ok" : String("That is not a valid update file (") + _updateError + ")");
                   if (_updateOk) _restartAtMs = millis() + 1500;
               },
               [this]() { handleUpload(); });
    _server.on("/", HTTP_GET, [this]() {
        _server.sendHeader("Cache-Control", "no-cache");
        _server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
    });
    _server.onNotFound([this]() {
        const String path = _server.uri();
        const Reply reply = request(_server.method() == HTTP_POST, path, [this](const char* name) {
            return _server.arg(name);
        });
        if (reply.status == 404) {
            // On the hotspot, anything else is a phone checking for a sign-in page.
            // From the home network it is just a missing page.
            if (_server.client().localIP() == WiFi.softAPIP()) {
                _server.sendHeader("Location", "http://" + _address + "/");
                _server.send(302, "text/plain", "");
            } else {
                _server.send(404, "text/plain", "Not found");
            }
            return;
        }
        _server.sendHeader("Cache-Control", "no-store");
        if (path == "/games.csv") {
            _server.sendHeader("Content-Disposition", "attachment; filename=\"mtg-games.csv\"");
        }
        _server.send(reply.status, reply.type, reply.body);
    });
    _setUp = true;
    return true;
}

// Stops the radio without tearing Wi-Fi down; rebuilding it logs errors.
void Portal::stop() {
    if (!_running) return;
    _server.stop();
    _dns.stop();
    MDNS.end();
    esp_wifi_stop();
    _running = false;
    _scanning = false;
    _homeIp = "";
    _revision++;
    _tracker.setNetwork("", "", "");
}

bool Portal::handle() {
    if (!_running) return false;
    _changed = false;
    _dns.processNextRequest();
    _server.handleClient();
    pollHome();
    keepReachable();
    if (_restartAtMs && static_cast<int32_t>(millis() - _restartAtMs) >= 0) {
        if (_beforeRestart) _beforeRestart();
        ESP.restart();
    }
    return _changed;
}

// The firmware file arrives in pieces; each goes straight into the spare program slot.
void Portal::handleUpload() {
    HTTPUpload& upload = _server.upload();
    if (upload.status == UPLOAD_FILE_START) {
        _updateOk = false;
        _updateError = "";
        // The page says how big the file is: the signature check needs it up front.
        _updateSize = static_cast<size_t>(_server.arg("size").toInt());
        if (!ota::setBusy(true)) {
            _updateError = "An update is already running";
        } else if (_updateSize < 1024 || !ota::beginUpdate(_updateSize)) {
            _updateError = _updateSize < 1024 ? "use the update page" : ota::updateError();
            ota::setBusy(false);
        }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (_updateError.length()) return;
        if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
            _updateError = ota::updateError();
            Update.abort();
            ota::setBusy(false);
            return;
        }
        const size_t total = _server.clientContentLength();
        if (_updateProgress && total) {
            const int percent = static_cast<int>(static_cast<uint64_t>(upload.totalSize) * 100 / total);
            static int shown = -1;
            if (percent != shown) {  // redrawing the screen is slow, so only when it moves
                shown = percent;
                _updateProgress(percent);
            }
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (_updateError.length()) return;
        if (Update.end(true)) {
            _updateOk = true;
        } else {
            _updateError = ota::updateError();
        }
        ota::setBusy(false);
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        ota::setBusy(false);
    }
}

// ---------------------------------------------------------------- home Wi-Fi

void Portal::applyHome() {
    if (!_running) return;
    _tryingNew = false;
    MDNS.end();
    _homeIp = "";
    _seeking = false;
    if (!_library.homeCount()) {
        _uplink = Uplink::None;
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
    } else {
        startSeek();
    }
    _revision++;
}

// Looks around for any remembered network and joins the strongest one.
void Portal::startSeek() {
    WiFi.mode(WIFI_AP_STA);
    WiFi.setAutoReconnect(false);
    WiFi.disconnect();
    esp_wifi_scan_stop();  // a scan still running would make the new one fail
    WiFi.scanDelete();
    _scanning = false;
    _uplink = Uplink::Connecting;
    _tryStartMs = millis();
    _seeking = WiFi.scanNetworks(true) != WIFI_SCAN_FAILED;
    if (!_seeking) connectTo(0);
}

void Portal::connectTo(int saved) {
    const String ssid = _library.homeNetwork(saved);
    const String password = _library.homePassword(saved);
    WiFi.setAutoReconnect(true);
    WiFi.begin(ssid.c_str(), password.length() ? password.c_str() : nullptr);
    _uplink = Uplink::Connecting;
    _tryStartMs = millis();
}

// Mesh routers forget where a quiet board is and then drop packets meant for it, so the
// page stops opening. A little traffic to the router now and then keeps the way open.
void Portal::keepReachable() {
    if (_uplink != Uplink::Connected || millis() - _pathMs < 3000) return;
    _pathMs = millis();
    static WiFiUDP udp;
    if (udp.beginPacket(WiFi.gatewayIP(), 9)) {
        udp.write(static_cast<uint8_t>(0));
        udp.endPacket();
    }
}

// Watches the connection. Runs every loop, so it stays cheap.
void Portal::pollHome() {
    if (_seeking) {
        const int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING) return;
        _seeking = false;
        int pick = -1, strength = -1000;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < _library.homeCount(); k++) {
                if (WiFi.SSID(i) == _library.homeNetwork(k) && WiFi.RSSI(i) > strength) {
                    pick = k;
                    strength = WiFi.RSSI(i);
                }
            }
        }
        WiFi.scanDelete();
        // Nothing seen (it may be hidden): try the remembered ones in turn.
        if (pick < 0) pick = _rotate++ % _library.homeCount();
        connectTo(pick);
        _revision++;
        return;
    }
    if (_uplink == Uplink::Offline && !_scanning && millis() >= _nextSeekMs) {
        startSeek();
        _revision++;
        return;
    }
    if (_scanning) {
        const int n = WiFi.scanComplete();
        if (n != WIFI_SCAN_RUNNING) {
            _scanning = false;
            _revision++;
        }
    }
    if (_uplink == Uplink::None) return;
    if (_seeking) return;
    const bool up = WiFi.status() == WL_CONNECTED;
    if (up && _uplink != Uplink::Connected) {
        _uplink = Uplink::Connected;
        _homeIp = WiFi.localIP().toString();
        if (_tryingNew) {
            _library.rememberHome(_try, _tryPassword);
            _tryingNew = false;
        }
        _try = _tryPassword = "";
        _failed = false;
        WiFi.setSleep(false);  // a dozing radio misses or delays requests
        startMdns();
        _revision++;
    } else if (!up && _uplink == Uplink::Connected) {
        _uplink = Uplink::Connecting;
        _tryStartMs = millis();
        _homeIp = "";
        _revision++;
    } else if (!up && _uplink == Uplink::Connecting && millis() - _tryStartMs > 20000) {
        if (_tryingNew) {
            _failed = true;  // went wrong: go back to the saved network, if any
            applyHome();
        } else {
            _uplink = Uplink::Offline;
            _nextSeekMs = millis() + 30000;  // then look for another remembered network
            WiFi.disconnect();
            _revision++;
        }
    }
}

void Portal::startMdns() {
    char host[24];
    snprintf(host, sizeof(host), "mtglife-%04x",
             static_cast<unsigned>((ESP.getEfuseMac() >> 32) & 0xFFFF));
    MDNS.end();
    if (MDNS.begin(host)) {
        MDNS.addService("http", "tcp", 80);
        _host = String(host) + ".local";
    } else {
        _host = "";
    }
}

ui::HomeNetwork::State Portal::homeState() {
    if (_failed) return Failed;
    switch (_uplink) {
        case Uplink::Connecting: return Connecting;
        case Uplink::Connected: return Connected;
        case Uplink::Offline: return Offline;
        default: return None;
    }
}

String Portal::homeName() {
    if (_tryingNew || _failed) return _try;
    if (_uplink == Uplink::Connected) return WiFi.SSID();
    return _library.homeNetwork(0);
}

void Portal::scan() {
    if (!_running || _scanning || _seeking) return;
    WiFi.mode(WIFI_AP_STA);
    WiFi.scanDelete();
    _scanning = WiFi.scanNetworks(true) != WIFI_SCAN_FAILED;
    _revision++;
}

int Portal::found(Found* out, int most) {
    const int n = WiFi.scanComplete();
    int count = 0;
    bool used[40] = {};
    for (int round = 0; round < most && n > 0; round++) {
        int best = -1;
        for (int i = 0; i < n && i < 40; i++) {
            if (used[i] || !WiFi.SSID(i).length()) continue;
            if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
        }
        if (best < 0) break;
        // Mark every copy of this name (one per access point) as taken.
        const String name = WiFi.SSID(best);
        for (int i = 0; i < n && i < 40; i++) {
            if (WiFi.SSID(i) == name) used[i] = true;
        }
        snprintf(out[count].ssid, sizeof(out[count].ssid), "%s", name.c_str());
        out[count].rssi = WiFi.RSSI(best);
        out[count].secure = WiFi.encryptionType(best) != WIFI_AUTH_OPEN;
        count++;
    }
    return count;
}

bool Portal::joinHome(const char* ssid, const char* password) {
    if (!_running || _library.importing() || !ssid || !*ssid) return false;
    _try = ssid;
    _tryPassword = password ? password : "";
    _tryingNew = true;
    _failed = false;
    MDNS.end();
    _homeIp = "";
    WiFi.mode(WIFI_AP_STA);
    WiFi.setAutoReconnect(true);
    WiFi.disconnect();
    WiFi.begin(ssid, _tryPassword.length() ? _tryPassword.c_str() : nullptr);
    _uplink = Uplink::Connecting;
    _tryStartMs = millis();
    _revision++;
    return true;
}

void Portal::forgetHome() {
    // Forgets the network shown; another remembered one may be joined instead.
    _library.forgetHome(_uplink == Uplink::Connected ? WiFi.SSID() : homeName());
    _failed = false;
    _try = _tryPassword = "";
    applyHome();
}

bool Portal::homeLogin(String& ssid, String& password) {
    if (_uplink != Uplink::Connected) return false;
    ssid = WiFi.SSID();
    for (int i = 0; i < _library.homeCount(); i++) {
        if (_library.homeNetwork(i) == ssid) {
            password = _library.homePassword(i);
            return true;
        }
    }
    return false;
}

Reply Portal::outcome(bool ok, const char* error, int id) {
    JsonDocument doc;
    doc["ok"] = ok;
    if (error) doc["error"] = error;
    if (id) doc["id"] = id;
    Reply reply;
    serializeJson(doc, reply.body);
    return reply;
}

Reply Portal::logReply() {
    JsonDocument doc(lib::PsramAllocator::instance());
    doc["joined"] = _tracker.isJoined();
    const journal::Journal& log = _tracker.log();
    doc["dropped"] = log.dropped;
    doc["seconds"] = log.playSeconds;
    JsonArray entries = doc["entries"].to<JsonArray>();
    for (int i = 0; i < log.size && !_tracker.isJoined(); i++) {
        const journal::Entry& e = log.get(i);
        char text[64];
        log.describe(e, _tracker.state(), text, sizeof(text));
        JsonObject out = entries.add<JsonObject>();
        out["at"] = e.at;
        out["round"] = e.round;
        out["by"] = e.source;
        out["text"] = text;
    }
    Reply reply;
    serializeJson(doc, reply.body);
    return reply;
}

Reply Portal::decksReply() {
    JsonDocument doc(lib::PsramAllocator::instance());
    doc["joined"] = _tracker.isJoined();
    doc["max"] = lib::MAX_DECKS;
    _library.decksJson(doc["decks"].to<JsonArray>());
    JsonArray seats = doc["seats"].to<JsonArray>();
    const game::Game& g = _tracker.state();
    for (int i = 0; i < g.count && _tracker.inGame(); i++) {
        JsonObject seat = seats.add<JsonObject>();
        char name[12];
        g.playerName(i, name, sizeof(name));
        seat["name"] = name;
        seat["player"] = _tracker.log().names[i];
        seat["deckId"] = g.players[i].deckId;
        seat["deck"] = g.players[i].deck;
    }
    // The Wi-Fi password is never sent back.
    doc["wifi"] = _library.homeNetwork();
    for (int i = 0; i < _library.homeCount(); i++) doc["wifiKnown"].add(_library.homeNetwork(i));
    doc["wifiState"] = static_cast<int>(homeState());
    doc["wifiAddress"] = _homeIp;
    doc["wifiHost"] = _host;
    doc["import"]["state"] = static_cast<int>(_library.importState());
    doc["import"]["message"] = _library.importMessage();
    doc["import"]["deck"] = _library.importedDeck();
    Reply reply;
    serializeJson(doc, reply.body);
    return reply;
}

Reply Portal::request(bool post, const String& path, const Args& arg) {
    const auto number = [&arg](const char* name) { return static_cast<int>(arg(name).toInt()); };
    Reply reply;
    if (!post) {
        if (path == "/state") {
            reply.body = stateJson();
        } else if (path == "/log") {
            return logReply();
        } else if (path == "/decks") {
            return decksReply();
        } else if (path == "/deck") {
            reply.body = _library.deckJson(number("id"));
            if (!reply.body.length()) return outcome(false, "No such deck");
        } else if (path == "/games") {
            reply.body = String("{\"joined\":") + (_tracker.isJoined() ? "true" : "false") +
                         ",\"games\":" + _library.gamesJson() + "}";
        } else if (path == "/game") {
            reply.body = _library.gameJson(number("id"));
            if (!reply.body.length()) return outcome(false, "No such game");
        } else if (path == "/games.csv") {
            reply.type = "text/csv; charset=utf-8";
            _library.writeGamesCsv(reply.body);
        } else {
            reply.status = 404;
        }
        return reply;
    }

    if (path == "/action") {
        const uint32_t id = strtoul(arg("id").c_str(), nullptr, 10);
        if (command(arg("type"), number("p"), number("from"), number("slot"), number("v"), id)) {
            _changed = true;
        }
        // Rejected or not, the reply shows the sender where the game really is.
        reply.body = stateJson();
        return reply;
    }
    if (path == "/seat") {
        const int player = number("p");
        if (_tracker.isJoined()) return outcome(false, "Do this on the host board");
        if (player < 0 || player >= game::MAX_PLAYERS) return outcome(false, "No such player");
        const String name = arg("name"), deck = arg("deck");
        if (arg("setName") == "1") _tracker.setPlayerName(player, name.c_str());
        if (deck.length()) {
            const int deckId = deck.toInt();
            char label[game::DECK_LABEL_SIZE] = "";
            if (deckId && !_library.deckLabel(deckId, label, sizeof(label))) {
                return outcome(false, "No such deck");
            }
            if (!_tracker.assignDeck(player, deckId, label, journal::FROM_PHONE)) {
                return outcome(false, "Start a game first");
            }
        }
        _changed = true;
        return outcome(true);
    }
    if (path == "/deck") {
        JsonDocument in(lib::PsramAllocator::instance());
        if (deserializeJson(in, arg("json"))) return outcome(false, "Couldn't read the deck");
        JsonDocument deck(lib::PsramAllocator::instance());
        const char* error = decks::clean(in.as<JsonObjectConst>(), deck);
        if (error) return outcome(false, error);
        const int id = _library.saveDeck(deck, error);
        _changed = true;
        return outcome(id > 0, error, id);
    }
    if (path == "/deck/delete") {
        _changed = true;
        return outcome(_library.deleteDeck(number("id")), nullptr);
    }
    if (path == "/games/delete") {
        _changed = true;
        if (arg("all") == "1") {
            _library.deleteAllGames();
            return outcome(true);
        }
        return outcome(_library.deleteGame(number("id")));
    }
    if (path == "/wifi") {
        const String ssid = arg("ssid"), password = arg("password");
        if (ssid.length() > 32 || password.length() > 63) {
            return outcome(false, "That name or password is too long");
        }
        if (ssid.length() && password.length() && password.length() < 8) {
            return outcome(false, "Wi-Fi passwords have at least 8 characters");
        }
        if (_library.importing()) return outcome(false, "Wait for the import to finish");
        if (ssid.length()) _library.rememberHome(ssid, password);
        else _library.forgetAllHome();
        _failed = false;
        applyHome();  // join it now, or leave it if the name is empty
        return outcome(true);
    }
    if (path == "/import") {
        const bool started = _library.startImport(arg("url"));
        return outcome(started, started ? nullptr : _library.importMessage());
    }
    if (path == "/time") {
        // The board has no clock of its own, so a phone lends it the time.
        const long long epoch = atoll(arg("epoch").c_str());
        if (epoch < 1700000000LL || epoch > 4000000000LL) return outcome(false, "Bad time");
        const timeval now{static_cast<time_t>(epoch), 0};
        settimeofday(&now, nullptr);
        _tracker.clockWasSet();
        return outcome(true);
    }
    reply.status = 404;
    return reply;
}

bool Portal::command(const String& type, int player, int from, int slot, int value,
                     uint32_t gameId) {
    static const struct {
        const char* name;
        ui::Command::Type type;
    } TYPES[] = {{"life", ui::Command::Life},       {"poison", ui::Command::Poison},
                 {"cast", ui::Command::Cast},       {"damage", ui::Command::Damage},
                 {"partner", ui::Command::Partner}, {"reset", ui::Command::Reset},
                 {"new", ui::Command::NewGame},     {"pick", ui::Command::PickFirst},
                 {"next", ui::Command::NextTurn},   {"undo", ui::Command::PreviousTurn},
                 {"turn", ui::Command::SetTurn},    {"end", ui::Command::EndGame},
                 {"energy", ui::Command::Energy},   {"experience", ui::Command::Experience},
                 {"monarch", ui::Command::Monarch}, {"initiative", ui::Command::Initiative},
                 {"daynight", ui::Command::DayNight}, {"undolast", ui::Command::Undo}};
    for (const auto& entry : TYPES) {
        if (type == entry.name) {
            return _tracker.apply({entry.type, player, from, slot, value, gameId});
        }
    }
    return false;
}

// The page shows exactly the counters listed here, so the game rules live only in
// game.h. All text is fixed or generated, so none of it needs escaping.
String Portal::stateJson() const {
    const game::Game& g = _tracker.state();
    const auto flag = [](bool value) { return value ? "true" : "false"; };
    String j;
    j.reserve(5120);
    j += "{\"id\":" + String(_tracker.gameId());
    j += ",\"version\":\"" + String(ota::VERSION) + "\"";
    j += ",\"inGame\":" + String(flag(_tracker.inGame()));
    j += ",\"linkLost\":" + String(flag(_tracker.linkLost()));
    j += ",\"format\":\"" + String(g.rules().name) + "\"";
    j += ",\"solo\":" + String(flag(g.solo()));
    j += ",\"canPartner\":" + String(flag(g.rules().partner));
    j += ",\"showDamage\":" + String(flag(g.rules().commanderDamage));
    j += ",\"lethalPoison\":" + String(g.rules().lethalPoison);
    j += ",\"turn\":" + String(g.turn) + ",\"round\":" + String(g.round);
    j += ",\"finished\":" + String(flag(g.finished)) + ",\"winner\":" + String(g.winner);
    j += ",\"monarch\":" + String(g.monarch) + ",\"initiative\":" + String(g.initiative);
    j += ",\"dayNight\":" + String(g.dayNight);
    j += ",\"lastStanding\":" + String(g.lastStanding());
    j += ",\"joined\":" + String(flag(_tracker.isJoined()));
    j += ",\"battery\":{\"pct\":" + String(_tracker.batteryPercent()) +
         ",\"usb\":" + String(flag(_tracker.onUsb())) + "}";
    j += ",\"pick\":{\"n\":" + String(_tracker.pickCount()) +
         ",\"who\":" + String(_tracker.pickResult()) + "}";
    j += ",\"players\":[";
    for (int i = 0; i < g.count; i++) {
        const game::Player& p = g.players[i];
        char text[16];
        if (i) j += ',';
        g.playerName(i, text, sizeof(text));
        j += "{\"name\":\"" + String(text) + "\"";
        j += ",\"deck\":\"" + String(p.deck) + "\",\"deckId\":" + String(p.deckId);
        j += ",\"life\":" + String(p.life) + ",\"poison\":" + String(p.poison);
        j += ",\"energy\":" + String(p.energy) + ",\"experience\":" + String(p.experience);
        j += ",\"partner\":" + String(p.partner);
        j += ",\"secondUsed\":" + String(flag(g.secondCommanderUsed(i)));
        j += ",\"worst\":" + String(p.worstCommanderDamage());
        j += ",\"damage\":[";
        game::DamageSource sources[game::MAX_DAMAGE_SOURCES];
        const int count = g.damageSources(i, sources);
        for (int k = 0; k < count; k++) {
            const game::DamageSource& s = sources[k];
            if (k) j += ',';
            g.damageLabel(s, false, text, sizeof(text));
            j += "{\"from\":" + String(s.from) + ",\"slot\":" + String(s.slot) +
                 ",\"label\":\"" + text + "\",\"value\":" +
                 String(p.commanderDamage[s.from][s.slot]) + "}";
        }
        j += "],\"taxes\":[";
        for (int slot = 0; slot < g.taxCount(i); slot++) {
            if (slot) j += ',';
            j += "{\"label\":\"" + String(g.taxLabel(i, slot)) + "\",\"value\":" +
                 String(p.tax(slot)) + "}";
        }
        j += "],\"out\":";
        const char* out = g.outReason(i);
        j += out ? "\"" + String(out) + "\"" : String("null");
        j += '}';
    }
    j += "]}";
    return j;
}

}  // namespace web
