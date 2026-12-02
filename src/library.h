#pragma once
// Everything this board keeps in files: the current game's log, finished games,
// saved decks, home Wi-Fi details and Archidekt imports. Use it from the main
// loop only; the import task never touches the files.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>

#include <vector>

#include "records.h"

namespace lib {

constexpr int MAX_DECKS = 40;
constexpr int MAX_GAMES = 100;  // the oldest is deleted to make room

// ArduinoJson memory in the 8MB of extra RAM.
struct PsramAllocator : ArduinoJson::Allocator {
    void* allocate(size_t size) override { return ps_malloc(size); }
    void deallocate(void* p) override { free(p); }
    void* reallocate(void* p, size_t size) override { return ps_realloc(p, size); }
    static PsramAllocator* instance() {
        static PsramAllocator allocator;
        return &allocator;
    }
};

class Library : public ui::Archive {
public:
    bool begin();
    bool ready() const { return _ready; }

    // ---- the current game's log
    bool loadJournal(journal::Journal& out);
    // Call often. Writes a few seconds after the log changes.
    void updateJournal(const journal::Journal& log, uint32_t now);
    void flushJournal(const journal::Journal& log);

    // ---- finished games (ui::Archive)
    void record(const game::Game& g, const journal::Journal& log) override;
    int gameCount() const override { return _games.size(); }
    bool gameAt(int newestFirst, ui::GameSummary& out) const override;
    String gamesJson();             // all games, newest first, without their logs
    String gameJson(int id);        // one game with its log, or ""
    void writeGamesCsv(String& out);
    bool deleteGame(int id);
    void deleteAllGames();

    // ---- decks
    int deckCount() const override { return _decks.size(); }
    bool deckAt(int index, ui::DeckInfo& out) const override;
    // Saves an already cleaned deck. Returns its number, or 0 with `error` set.
    int saveDeck(JsonDocument& deck, const char*& error);
    bool deleteDeck(int id);
    String deckJson(int id);
    void decksJson(JsonArray out) const;
    bool deckLabel(int id, char* out, size_t space) const;
    bool deckDetails(int id, JsonDocument& out);

    // ---- home Wi-Fi: the board joins it, and imports decks over it
    static constexpr int MAX_HOME = 5;  // networks remembered, most recent first
    int homeCount();
    String homeNetwork(int i = 0);
    String homePassword(int i = 0);  // for the board's own use; never sent to a phone
    void rememberHome(const String& ssid, const String& password);
    void forgetHome(const String& ssid);
    void forgetAllHome();

    // ---- Archidekt import
    enum ImportState { Idle, Importing, Imported, Failed };
    // Returns false, with the reason in importMessage(), if it can't start.
    bool startImport(const String& url);
    // Call often. Saves a finished download. Returns true when an import ends.
    bool handle();
    ImportState importState() const { return _import; }
    const char* importMessage() const { return _message; }
    int importedDeck() const { return _importedDeck; }
    bool importing() const { return _import == Importing; }

private:
    struct DeckEntry {
        int id;
        int cards;
        String name, commander, source, label;
    };
    struct GameEntry {
        int id;
        String title, detail;
    };

    String readFile(const String& path);
    bool writeFile(const String& path, const uint8_t* data, size_t size);
    void indexDeck(int id, JsonObjectConst deck);
    void indexGame(int id, JsonObjectConst gameRecord);
    int nextId(const char* key);
    static void importTask(void* self);
    void download();

    bool _ready = false;
    Preferences _prefs;
    std::vector<DeckEntry> _decks;
    std::vector<GameEntry> _games;  // oldest first

    uint32_t _journalSum = 0;
    uint32_t _journalSavedSum = 0;
    uint32_t _journalDirtyMs = 0;

    // Shared with the import task. The task writes them only while _import is
    // Importing, and sets _downloadDone last.
    volatile bool _downloadDone = false;
    ImportState _import = Idle;
    char _message[96] = "";
    int _importedDeck = 0;
    String _importSsid, _importPassword, _importUrl;
    long _importId = 0;
    JsonDocument* _downloaded = nullptr;
    const char* _downloadError = nullptr;
};

}  // namespace lib
