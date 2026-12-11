#pragma once
// Keeps the game in flash, so it survives losing power.
#include <Arduino.h>
#include <Preferences.h>

#include "game.h"
#include "settings.h"

namespace storage {

struct Snapshot {
    uint32_t magic;
    int32_t inGame;  // 0 while on the player count screen
    game::Game game;
};

constexpr uint32_t MAGIC = 0x4D544706;  // "MTG" + layout version
constexpr uint32_t QUIET_MS = 1000;     // save once changes pause this long
constexpr uint32_t MAX_WAIT_MS = 5000;  // ...but don't wait longer than this

class Store {
public:
    // Returns false if nothing usable has been saved.
    void begin() { _prefs.begin("mtglife", false); }

    bool load(Snapshot& out) {
        if (_prefs.getBytesLength(KEY) != sizeof(Snapshot)) return false;
        Snapshot s;
        _prefs.getBytes(KEY, &s, sizeof(s));
        if (s.magic != MAGIC) return false;
        s.game.sanitize();
        _saved = _latest = out = s;
        return true;
    }

    // Writes any unsaved change now, for just before powering off.
    void flush(const Snapshot& now) {
        if (same(now, _saved)) return;
        if (_prefs.putBytes(KEY, &now, sizeof(now)) == sizeof(now)) _saved = _latest = now;
    }

    settings::Settings loadSettings() {
        settings::Settings c;
        // Settings added by a later version keep their defaults.
        const size_t saved = _prefs.getBytesLength("settings");
        if (saved && saved <= sizeof(c.choice) && saved % sizeof(c.choice[0]) == 0) {
            _prefs.getBytes("settings", c.choice, saved);
        }
        c.sanitize();
        return c;
    }

    void saveSettings(const settings::Settings& c) {
        _prefs.putBytes("settings", c.choice, sizeof(c.choice));
    }

    // Call often with the current state. Writes are delayed to spare the flash.
    void update(const Snapshot& now, uint32_t ms) {
        if (!same(now, _latest)) {
            if (same(_latest, _saved)) _dirtySinceMs = ms;
            _latest = now;
            _changedMs = ms;
        }
        if (same(_latest, _saved)) return;
        if (ms - _changedMs < QUIET_MS && ms - _dirtySinceMs < MAX_WAIT_MS) return;
        if (_prefs.putBytes(KEY, &_latest, sizeof(_latest)) == sizeof(_latest)) {
            _saved = _latest;
        } else {
            _changedMs = _dirtySinceMs = ms;  // try again later
        }
    }

private:
    static constexpr const char* KEY = "game";
    static bool same(const Snapshot& a, const Snapshot& b) {
        return memcmp(&a, &b, sizeof(Snapshot)) == 0;
    }

    Preferences _prefs;
    Snapshot _saved{};
    Snapshot _latest{};
    uint32_t _changedMs = 0;
    uint32_t _dirtySinceMs = 0;
};

}  // namespace storage
