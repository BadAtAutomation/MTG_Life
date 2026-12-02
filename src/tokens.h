#pragma once
// Every Magic token, emblem and game aid the board carries, sorted into a tree:
// kind (creature, artifact, ...), then colour, then name. The list is data/tokens.tsv,
// built from Scryfall by tools/make_tokens.py, and is built into the firmware.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace tokens {

enum Kind { Creature, Artifact, Enchantment, Emblem, Other, KIND_COUNT };
enum Hue { White, Blue, Black, Red, Green, Multicolor, Colorless, HUE_COUNT };

inline const char* kindName(int k) {
    static const char* const NAMES[KIND_COUNT] = {"Creature", "Artifact", "Enchantment", "Emblem",
                                                  "Other"};
    return k >= 0 && k < KIND_COUNT ? NAMES[k] : "";
}
inline const char* hueName(int h) {
    static const char* const NAMES[HUE_COUNT] = {"White", "Blue", "Black", "Red",
                                                 "Green", "Multicolor", "Colorless"};
    return h >= 0 && h < HUE_COUNT ? NAMES[h] : "";
}

struct Entry {
    const char* name;
    const char* type;    // e.g. "Token Creature - Soldier"
    const char* power;   // "2/2", or "" when it has none
    const char* text;    // rules text; lines are separated by '\n'
    const char* colors;  // some of "WUBRG", or ""
};

class Catalog {
public:
    ~Catalog() { release(); }

    // Copies and splits the tab-separated list. Returns false if nothing usable was in it.
    bool load(const char* tsv, size_t size) {
        release();
        _text = static_cast<char*>(malloc(size + 1));
        if (!_text) return false;
        memcpy(_text, tsv, size);
        _text[size] = 0;
        size_t lines = 1;
        for (size_t i = 0; i < size; i++) lines += _text[i] == '\n';
        _entries = static_cast<Entry*>(malloc(lines * sizeof(Entry)));
        _kinds = static_cast<uint8_t*>(malloc(lines));
        _order = static_cast<uint16_t*>(malloc(lines * sizeof(uint16_t)));
        if (!_entries || !_kinds || !_order || lines > 60000) {
            release();
            return false;
        }

        char* p = _text;
        while (*p) {
            char* end = strchr(p, '\n');
            if (end) *end = 0;
            char* field[6];
            int n = 0;
            for (char* q = p; n < 6; n++) {
                field[n] = q;
                char* tab = strchr(q, '\t');
                if (!tab) {
                    n++;
                    break;
                }
                *tab = 0;
                q = tab + 1;
            }
            const int kind = n == 6 ? kindIndex(field[0]) : -1;
            if (kind >= 0 && field[2][0]) {
                unescape(field[5]);
                _entries[_total] = {field[2], field[3], field[4], field[5], field[1]};
                _kinds[_total] = static_cast<uint8_t>(kind);
                _total++;
            }
            if (!end) break;
            p = end + 1;
        }
        if (!_total) {
            release();
            return false;
        }

        // Group the entries by kind and colour. They are already sorted by name.
        int counts[KIND_COUNT * HUE_COUNT] = {};
        for (int i = 0; i < _total; i++) counts[_kinds[i] * HUE_COUNT + hueOf(_entries[i])]++;
        int sum = 0;
        for (int g = 0; g < KIND_COUNT * HUE_COUNT; g++) {
            _start[g] = static_cast<uint16_t>(sum);
            sum += counts[g];
        }
        _start[KIND_COUNT * HUE_COUNT] = static_cast<uint16_t>(sum);
        int fill[KIND_COUNT * HUE_COUNT] = {};
        for (int i = 0; i < _total; i++) {
            const int g = _kinds[i] * HUE_COUNT + hueOf(_entries[i]);
            _order[_start[g] + fill[g]++] = static_cast<uint16_t>(i);
        }
        return true;
    }

    bool loaded() const { return _total > 0; }
    int total() const { return _total; }
    int count(int kind, int hue) const {
        if (kind < 0 || kind >= KIND_COUNT || hue < 0 || hue >= HUE_COUNT || !_total) return 0;
        const int g = kind * HUE_COUNT + hue;
        return _start[g + 1] - _start[g];
    }
    int countKind(int kind) const {
        int n = 0;
        for (int h = 0; h < HUE_COUNT; h++) n += count(kind, h);
        return n;
    }
    // The i-th token of that kind and colour, in alphabetical order.
    const Entry& at(int kind, int hue, int i) const {
        return _entries[_order[_start[kind * HUE_COUNT + hue] + i]];
    }
    // Where that token sits in the whole list.
    int indexAt(int kind, int hue, int i) const { return _order[_start[kind * HUE_COUNT + hue] + i]; }
    // Entries are in the list sorted by kind, then name, so each kind is one run.
    int kindFirst(int kind) const {
        int i = 0;
        while (i < _total && _kinds[i] < kind) i++;
        return i;
    }
    // Any entry by its position in the whole list (for tests and tools).
    const Entry& entry(int i) const { return _entries[i]; }
    int kindOf(int i) const { return _kinds[i]; }

    static int hueOf(const Entry& e) {
        const size_t n = strlen(e.colors);
        if (n == 0) return Colorless;
        if (n > 1) return Multicolor;
        switch (e.colors[0]) {
            case 'W': return White;
            case 'U': return Blue;
            case 'B': return Black;
            case 'R': return Red;
            case 'G': return Green;
            default: return Colorless;
        }
    }

private:
    static int kindIndex(const char* name) {
        for (int k = 0; k < KIND_COUNT; k++) {
            if (strcmp(name, kindName(k)) == 0) return k;
        }
        return -1;
    }
    // The file writes a line break as backslash-n.
    static void unescape(char* s) {
        char* out = s;
        for (; *s; s++) {
            if (s[0] == '\\' && s[1] == 'n') {
                *out++ = '\n';
                s++;
            } else {
                *out++ = *s;
            }
        }
        *out = 0;
    }
    void release() {
        free(_text);
        free(_entries);
        free(_kinds);
        free(_order);
        _text = nullptr;
        _entries = nullptr;
        _kinds = nullptr;
        _order = nullptr;
        _total = 0;
    }

    char* _text = nullptr;
    Entry* _entries = nullptr;
    uint8_t* _kinds = nullptr;
    uint16_t* _order = nullptr;
    int _total = 0;
    uint16_t _start[KIND_COUNT * HUE_COUNT + 1] = {};
};

}  // namespace tokens
