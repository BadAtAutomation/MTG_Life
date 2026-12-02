#include "library.h"

#include <HTTPClient.h>
#include <LittleFS.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <sys/time.h>
#include <time.h>

#include <algorithm>

#include "decks.h"

namespace lib {
namespace {

const char* const JOURNAL_PATH = "/journal.bin";
constexpr uint32_t JOURNAL_MAGIC = 0x4D544A01;
constexpr uint32_t JOURNAL_DELAY_MS = 3000;
constexpr uint32_t JOIN_TIMEOUT_MS = 15000;
constexpr int MAX_DOWNLOAD = 3 * 1024 * 1024;
constexpr size_t MIN_FREE_BYTES = 64 * 1024;  // leave room for the live game

uint32_t checksum(const void* data, size_t size) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < size; i++) sum = (sum ^ p[i]) * 16777619u;
    return sum;
}

String deckPath(int id) { return "/decks/" + String(id) + ".json"; }
String gamePath(int id) { return "/games/" + String(id) + ".json"; }

// The number in a file name such as "12.json".
int idOf(const char* name) {
    const char* slash = strrchr(name, '/');
    return atoi(slash ? slash + 1 : name);
}

// Quotes a CSV field, and stops spreadsheets treating names as formulas.
String csvField(const char* text) {
    String out = "\"";
    if (*text && strchr("=+-@\t\r", *text)) out += '\'';
    for (; *text; text++) {
        if (*text == '"') out += '"';
        out += *text;
    }
    out += '"';
    return out;
}

}  // namespace

bool Library::begin() {
    // Formats the storage area the first time.
    _ready = LittleFS.begin(true);
    _prefs.begin("mtglib", false);
    if (!_ready) return false;
    LittleFS.mkdir("/decks");
    LittleFS.mkdir("/games");

    const auto scan = [this](const char* folder, const auto& visit) {
        std::vector<int> ids;
        File dir = LittleFS.open(folder);
        for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
            if (idOf(f.name()) > 0) ids.push_back(idOf(f.name()));
        }
        std::sort(ids.begin(), ids.end());
        for (int id : ids) visit(id);
    };
    scan("/decks", [this](int id) {
        JsonDocument doc(PsramAllocator::instance());
        if (!deserializeJson(doc, readFile(deckPath(id)))) indexDeck(id, doc.as<JsonObjectConst>());
    });
    scan("/games", [this](int id) {
        JsonDocument doc(PsramAllocator::instance());
        if (!deserializeJson(doc, readFile(gamePath(id)))) indexGame(id, doc.as<JsonObjectConst>());
    });
    return true;
}

String Library::readFile(const String& path) {
    if (!_ready || !LittleFS.exists(path)) return "";
    File f = LittleFS.open(path, "r");
    return f ? f.readString() : String();
}

// Writes beside the old file first, so losing power can't leave half a file.
bool Library::writeFile(const String& path, const uint8_t* data, size_t size) {
    if (!_ready) return false;
    const String temp = path + ".new";
    File f = LittleFS.open(temp, "w");
    if (!f) return false;
    const bool written = f.write(data, size) == size;
    f.close();
    if (!written) {
        LittleFS.remove(temp);
        return false;
    }
    return LittleFS.rename(temp, path);
}

int Library::nextId(const char* key) {
    const int id = _prefs.getInt(key, 0) + 1;
    _prefs.putInt(key, id > 9999 ? 1 : id);
    return id > 9999 ? 1 : id;
}

// ---------------------------------------------------------------- log

bool Library::loadJournal(journal::Journal& out) {
    if (!_ready || !LittleFS.exists(JOURNAL_PATH)) return false;
    File f = LittleFS.open(JOURNAL_PATH, "r");
    uint32_t magic = 0;
    if (!f || f.size() != sizeof(magic) + sizeof(out)) return false;
    f.read(reinterpret_cast<uint8_t*>(&magic), sizeof(magic));
    if (magic != JOURNAL_MAGIC) return false;
    f.read(reinterpret_cast<uint8_t*>(&out), sizeof(out));
    if (out.size > journal::CAPACITY || out.next >= journal::CAPACITY) {
        out.clear();
        return false;
    }
    for (auto& name : out.names) name[journal::NAME_SIZE - 1] = 0;
    _journalSum = _journalSavedSum = checksum(&out, sizeof(out));
    return true;
}

void Library::updateJournal(const journal::Journal& log, uint32_t now) {
    // The play clock alone isn't worth a write; it is saved with the next change.
    journal::Journal* copy = static_cast<journal::Journal*>(ps_malloc(sizeof(log)));
    if (!copy) return;
    memcpy(copy, &log, sizeof(log));
    copy->playSeconds = 0;
    const uint32_t sum = checksum(copy, sizeof(log));
    free(copy);
    if (sum != _journalSum) {
        _journalSum = sum;
        _journalDirtyMs = now;
    }
    if (_journalSum != _journalSavedSum && now - _journalDirtyMs >= JOURNAL_DELAY_MS) {
        flushJournal(log);
    }
}

void Library::flushJournal(const journal::Journal& log) {
    const size_t size = sizeof(uint32_t) + sizeof(log);
    uint8_t* buffer = static_cast<uint8_t*>(ps_malloc(size));
    if (!buffer) return;
    memcpy(buffer, &JOURNAL_MAGIC, sizeof(uint32_t));
    memcpy(buffer + sizeof(uint32_t), &log, sizeof(log));
    if (writeFile(JOURNAL_PATH, buffer, size)) _journalSavedSum = _journalSum;
    else _journalDirtyMs = millis();  // try again later
    free(buffer);
}

// ---------------------------------------------------------------- games

void Library::record(const game::Game& g, const journal::Journal& log) {
    if (!_ready) return;
    while (static_cast<int>(_games.size()) >= MAX_GAMES ||
           (!_games.empty() && LittleFS.totalBytes() - LittleFS.usedBytes() < MIN_FREE_BYTES)) {
        deleteGame(_games.front().id);
    }
    const int id = nextId("game");
    JsonDocument doc(PsramAllocator::instance());
    doc["id"] = id;
    doc["started"] = log.startedAt;
    const time_t now = time(nullptr);
    doc["ended"] = log.startedAt ? static_cast<uint32_t>(now) : 0;  // 0 = clock never set
    doc["seconds"] = log.playSeconds;
    doc["mode"] = g.rules().name;
    doc["solo"] = g.solo();
    doc["rounds"] = g.round;
    doc["turns"] = g.turnsPassed;
    doc["winner"] = g.winner;
    char winner[12] = "";
    if (g.winner >= 0) g.playerName(g.winner, winner, sizeof(winner));
    String result = g.winner >= 0 ? String(winner) + " wins" : String("Draw");
    if (g.solo()) result = g.winner >= 0 ? "Won" : "Lost";
    doc["result"] = result;

    JsonArray players = doc["players"].to<JsonArray>();
    for (int i = 0; i < g.count; i++) {
        const game::Player& p = g.players[i];
        JsonObject out = players.add<JsonObject>();
        char name[12];
        g.playerName(i, name, sizeof(name));
        out["seat"] = name;
        out["player"] = log.names[i];
        JsonDocument deck(PsramAllocator::instance());
        if (p.deckId && deckDetails(p.deckId, deck)) {
            out["deck"] = deck["name"];
            String commanders;
            for (JsonVariant c : deck["commanders"].as<JsonArray>()) {
                if (commanders.length()) commanders += " + ";
                commanders += c.as<const char*>();
            }
            out["commander"] = commanders;
            out["source"] = deck["source"];
            out["url"] = deck["url"];
        } else {
            out["deck"] = p.deck;  // the label survives even if the deck was deleted
        }
        out["life"] = p.life;
        out["poison"] = p.poison;
        out["worstCommanderDamage"] = p.worstCommanderDamage();
        int casts = p.casts[0] + p.casts[1];
        out["commanderCasts"] = casts;
        const char* reason = g.outReason(i);
        out["out"] = reason ? reason : "";
        out["outRound"] = log.outRound[i];
        out["outOrder"] = log.outOrder[i];
        out["won"] = g.winner == i || (g.solo() && g.winner >= 0);
    }
    JsonArray lines = doc["log"].to<JsonArray>();
    for (int i = 0; i < log.size; i++) {
        const journal::Entry& e = log.get(i);
        char text[64];
        log.describe(e, g, text, sizeof(text));
        JsonObject line = lines.add<JsonObject>();
        line["at"] = e.at;
        line["round"] = e.round;
        line["by"] = e.source;
        line["text"] = text;
    }
    doc["logDropped"] = log.dropped;

    String text;
    serializeJson(doc, text);
    if (writeFile(gamePath(id), reinterpret_cast<const uint8_t*>(text.c_str()), text.length())) {
        indexGame(id, doc.as<JsonObjectConst>());
    }
}

void Library::indexGame(int id, JsonObjectConst r) {
    GameEntry entry;
    entry.id = id;
    entry.title = String(r["mode"] | "") + (r["solo"] ? " SOLO: " : ": ") + (r["result"] | "");
    entry.detail = "Round " + String(r["rounds"] | 0) + ", " +
                   String((r["seconds"] | 0) / 60) + " min";
    const int winner = r["winner"] | -1;
    const char* deck = winner >= 0 ? (r["players"][winner]["deck"] | "") : "";
    if (*deck) entry.detail += String(", ") + String(deck).substring(0, 15);
    // Numbers wrap after 9999, so insert in file order and keep the newest last.
    _games.push_back(entry);
}

bool Library::gameAt(int newestFirst, ui::GameSummary& out) const {
    const int i = static_cast<int>(_games.size()) - 1 - newestFirst;
    if (newestFirst < 0 || i < 0) return false;
    snprintf(out.title, sizeof(out.title), "%s", _games[i].title.c_str());
    snprintf(out.detail, sizeof(out.detail), "%s", _games[i].detail.c_str());
    return true;
}

String Library::gameJson(int id) { return id > 0 ? readFile(gamePath(id)) : String(); }

String Library::gamesJson() {
    String out = "[";
    for (int i = static_cast<int>(_games.size()) - 1; i >= 0; i--) {
        JsonDocument doc(PsramAllocator::instance());
        if (deserializeJson(doc, readFile(gamePath(_games[i].id)))) continue;
        doc.remove("log");
        String one;
        serializeJson(doc, one);
        if (out.length() > 1) out += ',';
        out += one;
    }
    out += ']';
    return out;
}

// One row per player per game, which spreadsheets can summarise.
void Library::writeGamesCsv(String& out) {
    out = "game,ended_utc,minutes,mode,rounds,result,seat,player,deck,commander,source,url,"
          "won,life,poison,worst_commander_damage,out,out_round,out_order\r\n";
    for (const GameEntry& entry : _games) {
        JsonDocument doc(PsramAllocator::instance());
        if (deserializeJson(doc, readFile(gamePath(entry.id)))) continue;
        char when[24] = "";
        const time_t ended = doc["ended"] | 0;
        if (ended) strftime(when, sizeof(when), "%Y-%m-%d %H:%M", gmtime(&ended));
        for (JsonObject p : doc["players"].as<JsonArray>()) {
            out += String(entry.id) + ',' + when + ',' + String((doc["seconds"] | 0) / 60) + ',' +
                   csvField(doc["mode"] | "") + ',' + String(doc["rounds"] | 0) + ',' +
                   csvField(doc["result"] | "") + ',';
            for (const char* key : {"seat", "player", "deck", "commander", "source", "url"}) {
                out += csvField(p[key] | "") + ',';
            }
            out += String(p["won"] ? "yes" : "no") + ',' + String(p["life"] | 0) + ',' +
                   String(p["poison"] | 0) + ',' + String(p["worstCommanderDamage"] | 0) + ',' +
                   csvField(p["out"] | "") + ',' + String(p["outRound"] | 0) + ',' +
                   String(p["outOrder"] | 0) + "\r\n";
        }
    }
}

bool Library::deleteGame(int id) {
    for (size_t i = 0; i < _games.size(); i++) {
        if (_games[i].id != id) continue;
        LittleFS.remove(gamePath(id));
        _games.erase(_games.begin() + i);
        return true;
    }
    return false;
}

void Library::deleteAllGames() {
    while (!_games.empty()) deleteGame(_games.back().id);
}

// ---------------------------------------------------------------- decks

void Library::indexDeck(int id, JsonObjectConst deck) {
    char label[game::DECK_LABEL_SIZE];
    decks::shortLabel(deck, label, sizeof(label));
    const DeckEntry entry{id, deck["count"] | 0, deck["name"] | "", deck["commanders"][0] | "",
                          deck["source"] | "", label};
    for (DeckEntry& d : _decks) {
        if (d.id == id) {
            d = entry;
            return;
        }
    }
    _decks.push_back(entry);
}

int Library::saveDeck(JsonDocument& deck, const char*& error) {
    error = nullptr;
    if (!_ready) {
        error = "Storage isn't available";
        return 0;
    }
    if (static_cast<int>(_decks.size()) >= MAX_DECKS) {
        error = "The deck list is full. Delete a deck first";
        return 0;
    }
    const int id = nextId("deck");
    deck["id"] = id;
    String text;
    serializeJson(deck, text);
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < text.length() + MIN_FREE_BYTES ||
        !writeFile(deckPath(id), reinterpret_cast<const uint8_t*>(text.c_str()), text.length())) {
        error = "Not enough storage";
        return 0;
    }
    indexDeck(id, deck.as<JsonObjectConst>());
    return id;
}

bool Library::deleteDeck(int id) {
    for (size_t i = 0; i < _decks.size(); i++) {
        if (_decks[i].id != id) continue;
        LittleFS.remove(deckPath(id));
        _decks.erase(_decks.begin() + i);
        return true;
    }
    return false;
}

String Library::deckJson(int id) { return id > 0 ? readFile(deckPath(id)) : String(); }

bool Library::deckDetails(int id, JsonDocument& out) {
    const String text = deckJson(id);
    return text.length() && !deserializeJson(out, text);
}

void Library::decksJson(JsonArray out) const {
    for (const DeckEntry& d : _decks) {
        JsonObject o = out.add<JsonObject>();
        o["id"] = d.id;
        o["name"] = d.name;
        o["commander"] = d.commander;
        o["source"] = d.source;
        o["count"] = d.cards;
    }
}

bool Library::deckAt(int index, ui::DeckInfo& out) const {
    if (index < 0 || index >= static_cast<int>(_decks.size())) return false;
    const DeckEntry& d = _decks[index];
    out.id = d.id;
    snprintf(out.label, sizeof(out.label), "%s", d.label.c_str());
    // The screen font only has plain characters.
    String name = d.name;
    for (size_t i = 0; i < name.length(); i++) {
        if (static_cast<unsigned char>(name[i]) > 126) name.setCharAt(i, '?');
    }
    snprintf(out.name, sizeof(out.name), "%s", name.c_str());
    return true;
}

bool Library::deckLabel(int id, char* out, size_t space) const {
    for (const DeckEntry& d : _decks) {
        if (d.id == id) {
            snprintf(out, space, "%s", d.label.c_str());
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- home Wi-Fi

// The newest is kept under "ssid"/"pass", as before there were several.
static String homeKey(const char* kind, int i) {
    if (i == 0) return String(kind[0] == 's' ? "ssid" : "pass");
    return String(kind) + String(i);
}

String Library::homeNetwork(int i) {
    return i >= 0 && i < MAX_HOME ? _prefs.getString(homeKey("s", i).c_str(), "") : String();
}
String Library::homePassword(int i) {
    return i >= 0 && i < MAX_HOME ? _prefs.getString(homeKey("p", i).c_str(), "") : String();
}
int Library::homeCount() {
    int n = 0;
    while (n < MAX_HOME && homeNetwork(n).length()) n++;
    return n;
}

void Library::rememberHome(const String& ssid, const String& password) {
    if (!ssid.length()) return;
    String names[MAX_HOME], passwords[MAX_HOME];
    int n = 0;
    names[n] = ssid;
    passwords[n++] = password;
    for (int i = 0; i < MAX_HOME && n < MAX_HOME; i++) {
        const String name = homeNetwork(i);
        if (!name.length()) break;
        if (name == ssid) continue;
        names[n] = name;
        passwords[n++] = homePassword(i);
    }
    for (int i = 0; i < MAX_HOME; i++) {
        _prefs.putString(homeKey("s", i).c_str(), i < n ? names[i] : String());
        _prefs.putString(homeKey("p", i).c_str(), i < n ? passwords[i] : String());
    }
}

void Library::forgetHome(const String& ssid) {
    String names[MAX_HOME], passwords[MAX_HOME];
    int n = 0;
    for (int i = 0; i < MAX_HOME; i++) {
        const String name = homeNetwork(i);
        if (!name.length()) break;
        if (name == ssid) continue;
        names[n] = name;
        passwords[n++] = homePassword(i);
    }
    for (int i = 0; i < MAX_HOME; i++) {
        _prefs.putString(homeKey("s", i).c_str(), i < n ? names[i] : String());
        _prefs.putString(homeKey("p", i).c_str(), i < n ? passwords[i] : String());
    }
}

void Library::forgetAllHome() {
    for (int i = 0; i < MAX_HOME; i++) {
        _prefs.putString(homeKey("s", i).c_str(), String());
        _prefs.putString(homeKey("p", i).c_str(), String());
    }
}

// ---------------------------------------------------------------- import

bool Library::startImport(const String& url) {
    if (_import == Importing) return false;
    const auto refuse = [this](const char* why) {
        _import = Failed;
        snprintf(_message, sizeof(_message), "%s", why);
        return false;
    };
    _importId = decks::archidektId(url.c_str());
    if (_importId <= 0) return refuse("That isn't an Archidekt deck link");
    _importSsid = homeNetwork();
    _importPassword = _prefs.getString("pass", "");
    if (!_importSsid.length()) return refuse("Add your home Wi-Fi first");
    _importUrl = "https://archidekt.com/decks/" + String(_importId);
    _downloadDone = false;
    _downloadError = nullptr;
    _importedDeck = 0;
    _import = Importing;
    snprintf(_message, sizeof(_message), "Importing...");
    if (xTaskCreate(importTask, "import", 16384, this, 1, nullptr) != pdPASS) {
        return refuse("Not enough memory to import");
    }
    return true;
}

void Library::importTask(void* self) {
    Library* library = static_cast<Library*>(self);
    library->download();
    library->_downloadDone = true;
    vTaskDelete(nullptr);
}

// Fetches one deck over the home network, joining it first if the board isn't
// already on it. The board stays on it afterwards; the hotspot stays up too.
void Library::download() {
    if (WiFi.status() != WL_CONNECTED) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.begin(_importSsid.c_str(), _importPassword.c_str());
    }
    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < JOIN_TIMEOUT_MS) delay(100);
    if (WiFi.status() != WL_CONNECTED) {
        _downloadError = "Couldn't join your home Wi-Fi";
    } else {
        NetworkClientSecure client;
        client.useBuiltinCACertBundle();  // check that it really is Archidekt
        HTTPClient http;
        http.useHTTP10(true);  // so the reply can be read as it arrives
        http.setConnectTimeout(10000);
        http.setTimeout(10000);
        http.setUserAgent("MTG-Life-Tracker");
        const String address = "https://archidekt.com/api/decks/" + String(_importId) + "/";
        if (!http.begin(client, address)) {
            _downloadError = "Couldn't reach Archidekt";
        } else {
            const int code = http.GET();
            if (code == 404) {
                _downloadError = "Deck not found. Is it public?";
            } else if (code != 200) {
                _downloadError = "Archidekt didn't send the deck";
            } else if (http.getSize() > MAX_DOWNLOAD) {
                _downloadError = "That deck is too big";
            } else {
                JsonDocument filter;
                decks::archidektFilter(filter);
                JsonDocument reply(PsramAllocator::instance());
                const DeserializationError bad = deserializeJson(
                    reply, http.getStream(), DeserializationOption::Filter(filter));
                if (bad) {
                    _downloadError = "Couldn't read Archidekt's reply";
                } else {
                    _downloaded = new JsonDocument(PsramAllocator::instance());
                    _downloadError = decks::fromArchidekt(reply.as<JsonObjectConst>(),
                                                          _importUrl.c_str(), *_downloaded);
                }
            }
            http.end();
        }
    }
}

bool Library::handle() {
    if (_import != Importing || !_downloadDone) return false;
    _downloadDone = false;
    const char* error = _downloadError;
    if (!error && _downloaded) _importedDeck = saveDeck(*_downloaded, error);
    delete _downloaded;
    _downloaded = nullptr;
    _importPassword = "";
    _import = error ? Failed : Imported;
    snprintf(_message, sizeof(_message), "%s", error ? error : "Deck imported");
    return true;
}

}  // namespace lib
