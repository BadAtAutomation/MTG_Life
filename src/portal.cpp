#include "portal.h"

#include "decks.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <sys/time.h>

// web/index.html, built into the firmware (see platformio.ini).
extern const char INDEX_HTML[] asm("_binary_web_index_html_start");

namespace web {
namespace {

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
            // Anything else is a phone checking for a sign-in page.
            _server.sendHeader("Location", "http://" + _address + "/");
            _server.send(302, "text/plain", "");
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
    esp_wifi_stop();
    _running = false;
    _tracker.setNetwork("", "", "");
}

bool Portal::handle() {
    if (!_running) return false;
    _changed = false;
    _dns.processNextRequest();
    _server.handleClient();
    return _changed;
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
        _library.setHomeNetwork(ssid, password);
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
                 {"turn", ui::Command::SetTurn},    {"end", ui::Command::EndGame}};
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
    j += ",\"inGame\":" + String(flag(_tracker.inGame()));
    j += ",\"linkLost\":" + String(flag(_tracker.linkLost()));
    j += ",\"format\":\"" + String(g.rules().name) + "\"";
    j += ",\"solo\":" + String(flag(g.solo()));
    j += ",\"canPartner\":" + String(flag(g.rules().partner));
    j += ",\"showDamage\":" + String(flag(g.rules().commanderDamage));
    j += ",\"lethalPoison\":" + String(g.rules().lethalPoison);
    j += ",\"turn\":" + String(g.turn) + ",\"round\":" + String(g.round);
    j += ",\"finished\":" + String(flag(g.finished)) + ",\"winner\":" + String(g.winner);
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
