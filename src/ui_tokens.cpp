// The token browser. Most kinds go kind, colour, name. Creatures go first letter,
// name, power/toughness, colour, and skip any step that has only one answer.
#include "ui.h"
#include "ui_style.h"

namespace ui {
namespace {

constexpr int ROW_H = 30, ROW_PITCH = 32, ROWS = 5, LIST_TOP = 34;
constexpr int PAGE_JUMP = 25;
constexpr int FOOT_X = 70, FOOT_W = 180;  // the single BACK button
constexpr int MAX_TEXT_LINES = 64;
constexpr int MAX_CAND = 64;    // tokens sharing one creature name
constexpr int MAX_NAMES = 128;  // creature names under one letter
constexpr int MAX_PT = 24;

const uint32_t HUE_COLORS[tokens::HUE_COUNT] = {0x8C8A70u, 0x1F4E8Cu, 0x3A3A3Au, 0x8C2A2Au,
                                               0x1F6B3Au, 0x8A5A12u, 0x606060u};

Tracker::Rect row(int i) { return {6, LIST_TOP + i * ROW_PITCH, 308, ROW_H}; }
Tracker::Rect foot(int i) {
    static const int X[4] = {6, 84, 162, 240};
    return {X[i], FOOT_Y, 74, FOOT_H};
}
Tracker::Rect gridCell(int i, int columns, int cellW, int cellH, int pitchX, int pitchY) {
    return {6 + i % columns * pitchX, LIST_TOP + i / columns * pitchY, cellW, cellH};
}

// Names starting with a digit or symbol are filed under '#'.
char letterOf(const char* name) {
    const char c = name[0];
    if (c >= 'a' && c <= 'z') return static_cast<char>(c - 32);
    return c >= 'A' && c <= 'Z' ? c : '#';
}

// Sorts "1/1" before "2/2" and "10/10" last; a star counts as large.
int ptKey(const char* pt) {
    const char* slash = strchr(pt, '/');
    if (!slash) return 1000000;
    const int power = pt[0] == '*' ? 99 : atoi(pt);
    const int toughness = slash[1] == '*' ? 99 : atoi(slash + 1);
    return power * 100 + toughness;
}

// Splits text into lines that fit `width`, keeping the writer's line breaks.
int wrapText(LovyanGFX& g, const char* text, int width, String* out, int most) {
    int lines = 0;
    const char* p = text;
    while (true) {
        const char* end = strchr(p, '\n');
        const String paragraph = end ? String(p).substring(0, end - p) : String(p);
        if (!paragraph.length()) {
            if (lines < most) out[lines++] = "";
        } else {
            String line;
            int at = 0;
            while (at < static_cast<int>(paragraph.length()) && lines < most) {
                int space = paragraph.indexOf(' ', at);
                if (space < 0) space = paragraph.length();
                const String word = paragraph.substring(at, space);
                const String joined = line.length() ? line + " " + word : word;
                if (line.length() && g.textWidth(joined) > width) {
                    out[lines++] = line;
                    line = word;
                } else {
                    line = joined;
                }
                at = space + 1;
            }
            if (line.length() && lines < most) out[lines++] = line;
        }
        if (!end) break;
        p = end + 1;
    }
    return lines;
}

String fitText(LovyanGFX& g, String s, int width) {
    if (g.textWidth(s) <= width) return s;
    while (s.length() > 2 && g.textWidth(s + "..") > width) s.remove(s.length() - 1);
    return s + "..";
}

// The different power/toughness values among some entries, smallest first.
int distinctPt(const tokens::Catalog& all, const int* entries, int count, const char** out) {
    int n = 0;
    for (int i = 0; i < count && n < MAX_PT; i++) {
        const char* pt = all.entry(entries[i]).power;
        bool seen = false;
        for (int k = 0; k < n; k++) seen = seen || strcmp(out[k], pt) == 0;
        if (!seen) out[n++] = pt;
    }
    for (int a = 1; a < n; a++) {
        for (int b = a; b > 0 && ptKey(out[b]) < ptKey(out[b - 1]); b--) {
            const char* t = out[b];
            out[b] = out[b - 1];
            out[b - 1] = t;
        }
    }
    return n;
}

}  // namespace

void Tracker::openTokens() {
    if (!_tokens) return;
    _tokenStep = TokenStep::Kind;
    _tokenNote = nullptr;
    _tokenCard = -1;
    _screen = Screen::Tokens;
}

void Tracker::leaveTokens() { leaveSideScreen(); }

// Colours that have tokens of the chosen kind, in order. Returns how many.
int Tracker::tokenHues(int* out) const {
    int n = 0;
    for (int h = 0; h < tokens::HUE_COUNT; h++) {
        if (_tokens->count(_tokenKind, h) > 0) out[n++] = h;
    }
    return n;
}

// ---------------------------------------------------------------- creatures

// The creature entries that match the name and any power/toughness or colour chosen.
int Tracker::creatureCandidates(int* out, int most) const {
    int n = 0;
    if (_cName < 0) return 0;
    const char* name = _tokens->entry(_cName).name;
    const int end = _tokens->kindFirst(tokens::Creature) + _tokens->countKind(tokens::Creature);
    for (int i = _cName; i < end && n < most; i++) {
        const tokens::Entry& e = _tokens->entry(i);
        if (strcmp(e.name, name) != 0) break;
        if (_cPt[0] && strcmp(e.power, _cPt) != 0) continue;
        if (_cHue >= 0 && tokens::Catalog::hueOf(e) != _cHue) continue;
        out[n++] = i;
    }
    return n;
}

// The first entry of each creature name that starts with `letter`.
int Tracker::creatureNames(int letter, int* firsts, int most) const {
    int n = 0;
    const int begin = _tokens->kindFirst(tokens::Creature);
    const int end = begin + _tokens->countKind(tokens::Creature);
    for (int i = begin; i < end && n < most; i++) {
        const char* name = _tokens->entry(i).name;
        if (i > begin && strcmp(name, _tokens->entry(i - 1).name) == 0) continue;
        if (letter < 0 || letterOf(name) == letter) firsts[n++] = i;
    }
    return n;
}

Tracker::CreatureStep Tracker::creatureStep(int* cand, int* count) const {
    *count = 0;
    if (_cLetter < 0) return CreatureStep::Letter;
    if (_cName < 0) return CreatureStep::Name;
    const int n = creatureCandidates(cand, MAX_CAND);
    *count = n;
    if (_tokenCard >= 0 || n <= 1) return CreatureStep::Card;
    // More than one power/toughness, or more than one colour, left to choose?
    for (int i = 1; i < n; i++) {
        if (strcmp(_tokens->entry(cand[i]).power, _tokens->entry(cand[0]).power) != 0) {
            return CreatureStep::Pt;
        }
    }
    for (int i = 1; i < n; i++) {
        if (tokens::Catalog::hueOf(_tokens->entry(cand[i])) !=
            tokens::Catalog::hueOf(_tokens->entry(cand[0]))) {
            return CreatureStep::Color;
        }
    }
    return CreatureStep::Variants;
}

// Goes back one choice, skipping steps that were skipped on the way in.
// Returns false when there is nothing left to undo, so the caller leaves creatures.
bool Tracker::backCreature() {
    int cand[MAX_CAND], count;
    while (true) {
        if (_tokenCard >= 0) {
            _tokenCard = -1;
        } else if (_cHue >= 0) {
            _cHue = -1;
        } else if (_cPt[0]) {
            _cPt[0] = 0;
        } else if (_cName >= 0) {
            _cName = -1;
            _tokenTop = 0;
        } else if (_cLetter >= 0) {
            _cLetter = -1;
        } else {
            return false;
        }
        if (creatureStep(cand, &count) != CreatureStep::Card) return true;
    }
}

void Tracker::tapCreature(int x, int y) {
    int cand[MAX_CAND], count;
    const CreatureStep step = creatureStep(cand, &count);
    const auto back = [&]() {
        if (!backCreature()) {
            _tokenStep = TokenStep::Kind;
            _cLetter = -1;
        }
        _tokenTop = 0;
    };
    const Rect single{FOOT_X, FOOT_Y, FOOT_W, FOOT_H};
    switch (step) {
        case CreatureStep::Letter: {
            if (single.contains(x, y)) {
                _tokenStep = TokenStep::Kind;
                return;
            }
            int shown = 0;
            for (int c = 'A'; c <= 'Z' + 1; c++) {
                const char letter = c == 'Z' + 1 ? '#' : static_cast<char>(c);
                int firsts[1];
                if (!creatureNames(letter, firsts, 1)) continue;
                if (gridCell(shown, 6, 48, 36, 52, 40).contains(x, y)) {
                    _cLetter = letter;
                    _tokenTop = 0;
                    return;
                }
                shown++;
            }
            break;
        }
        case CreatureStep::Name: {
            int firsts[MAX_NAMES];
            const int n = creatureNames(_cLetter, firsts, MAX_NAMES);
            if (foot(0).contains(x, y)) {
                back();
            } else if (foot(1).contains(x, y)) {
                _tokenTop = _tokenTop >= ROWS ? _tokenTop - ROWS : 0;
            } else if (foot(2).contains(x, y)) {
                if (_tokenTop + ROWS < n) _tokenTop += ROWS;
            } else if (foot(3).contains(x, y)) {
                _tokenTop += PAGE_JUMP;
                if (_tokenTop >= n) _tokenTop = 0;
            } else {
                for (int i = 0; i < ROWS && _tokenTop + i < n; i++) {
                    if (!row(i).contains(x, y)) continue;
                    _cName = firsts[_tokenTop + i];
                    _cPt[0] = 0;
                    _cHue = -1;
                    _tokenCard = -1;
                    _tokenTop = 0;
                    return;
                }
            }
            break;
        }
        case CreatureStep::Pt: {
            if (single.contains(x, y)) {
                back();
                return;
            }
            const char* values[MAX_PT];
            const int n = distinctPt(*_tokens, cand, count, values);
            for (int i = 0; i < n; i++) {
                if (!gridCell(i, 4, 74, 34, 78, 40).contains(x, y)) continue;
                snprintf(_cPt, sizeof(_cPt), "%s", values[i]);
                return;
            }
            break;
        }
        case CreatureStep::Color: {
            if (single.contains(x, y)) {
                back();
                return;
            }
            int hues[tokens::HUE_COUNT], n = 0, per[tokens::HUE_COUNT] = {};
            for (int i = 0; i < count; i++) per[tokens::Catalog::hueOf(_tokens->entry(cand[i]))]++;
            for (int h = 0; h < tokens::HUE_COUNT; h++) {
                if (per[h]) hues[n++] = h;
            }
            for (int i = 0; i < n; i++) {
                if (!gridCell(i, 2, 150, 36, 158, 40).contains(x, y)) continue;
                _cHue = hues[i];
                return;
            }
            break;
        }
        case CreatureStep::Variants:
            if (foot(0).contains(x, y)) {
                back();
            } else if (foot(1).contains(x, y)) {
                _tokenTop = _tokenTop >= ROWS ? _tokenTop - ROWS : 0;
            } else if (foot(2).contains(x, y)) {
                if (_tokenTop + ROWS < count) _tokenTop += ROWS;
            } else if (foot(3).contains(x, y)) {
                _tokenTop += PAGE_JUMP;
                if (_tokenTop >= count) _tokenTop = 0;
            } else {
                for (int i = 0; i < ROWS && _tokenTop + i < count; i++) {
                    if (!row(i).contains(x, y)) continue;
                    _tokenCard = cand[_tokenTop + i];
                    _tokenScroll = 0;
                    _tokenNote = nullptr;
                    return;
                }
            }
            break;
        case CreatureStep::Card:
            if (foot(0).contains(x, y)) {
                back();
            } else if (foot(1).contains(x, y)) {
                if (_tokenScroll > 0) _tokenScroll--;
            } else if (foot(2).contains(x, y)) {
                _tokenScroll++;
            } else if (foot(3).contains(x, y)) {
                _tokenNote = "Printer not set up yet";
            }
            break;
    }
}

// ---------------------------------------------------------------- tapping

void Tracker::tapTokens(int x, int y) {
    if (!_tokens) {
        leaveTokens();
        return;
    }
    if (_tokenStep == TokenStep::Creature) {
        tapCreature(x, y);
        return;
    }
    int hues[tokens::HUE_COUNT];
    switch (_tokenStep) {
        case TokenStep::Kind:
            if (Rect{FOOT_X, FOOT_Y, FOOT_W, FOOT_H}.contains(x, y)) {
                leaveTokens();
                return;
            }
            for (int k = 0; k < tokens::KIND_COUNT; k++) {
                if (!row(k).contains(x, y) || !_tokens->countKind(k)) continue;
                _tokenKind = k;
                if (k == tokens::Creature) {
                    _tokenStep = TokenStep::Creature;
                    _cLetter = _cName = _cHue = -1;
                    _cPt[0] = 0;
                    _tokenCard = -1;
                    _tokenTop = 0;
                    return;
                }
                const int n = tokenHues(hues);
                if (n == 1) {  // only one colour: no need to ask
                    _tokenHue = hues[0];
                    _tokenTop = 0;
                    _tokenStep = TokenStep::List;
                } else {
                    _tokenStep = TokenStep::Hue;
                }
                return;
            }
            break;
        case TokenStep::Hue: {
            if (Rect{FOOT_X, FOOT_Y, FOOT_W, FOOT_H}.contains(x, y)) {
                _tokenStep = TokenStep::Kind;
                return;
            }
            const int n = tokenHues(hues);
            for (int i = 0; i < n; i++) {
                if (!gridCell(i, 2, 150, 36, 158, 40).contains(x, y)) continue;
                _tokenHue = hues[i];
                _tokenTop = 0;
                _tokenStep = TokenStep::List;
                return;
            }
            break;
        }
        case TokenStep::List: {
            const int total = _tokens->count(_tokenKind, _tokenHue);
            if (foot(0).contains(x, y)) {
                _tokenStep = tokenHues(hues) > 1 ? TokenStep::Hue : TokenStep::Kind;
            } else if (foot(1).contains(x, y)) {
                _tokenTop = _tokenTop >= ROWS ? _tokenTop - ROWS : 0;
            } else if (foot(2).contains(x, y)) {
                if (_tokenTop + ROWS < total) _tokenTop += ROWS;
            } else if (foot(3).contains(x, y)) {
                _tokenTop += PAGE_JUMP;
                if (_tokenTop >= total) _tokenTop = 0;
            } else {
                for (int i = 0; i < ROWS && _tokenTop + i < total; i++) {
                    if (!row(i).contains(x, y)) continue;
                    _tokenCard = _tokens->indexAt(_tokenKind, _tokenHue, _tokenTop + i);
                    _tokenScroll = 0;
                    _tokenNote = nullptr;
                    _tokenStep = TokenStep::Card;
                    return;
                }
            }
            break;
        }
        case TokenStep::Card:
            if (foot(0).contains(x, y)) {
                _tokenCard = -1;
                _tokenStep = TokenStep::List;
            } else if (foot(1).contains(x, y)) {
                if (_tokenScroll > 0) _tokenScroll--;
            } else if (foot(2).contains(x, y)) {
                _tokenScroll++;  // drawing keeps it in range
            } else if (foot(3).contains(x, y)) {
                _tokenNote = "Printer not set up yet";
            }
            break;
        case TokenStep::Creature: break;
    }
}

// ---------------------------------------------------------------- drawing

// One token's details: name, power/toughness, type and rules text.
void Tracker::drawTokenCard(int index) {
    const tokens::Entry& e = _tokens->entry(index);
    _frame.setTextDatum(lgfx::top_left);
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    const int nameWidth = e.power[0] ? 232 : 308;
    _frame.drawString(fitText(_frame, e.name, nameWidth), 6, 30);
    if (e.power[0]) {
        _frame.setTextDatum(lgfx::top_right);
        _frame.setTextColor(YELLOW);
        _frame.drawString(e.power, SCREEN_W - 6, 30);
        _frame.setTextDatum(lgfx::top_left);
    }
    _frame.setTextColor(0xC0C0C0u);
    _frame.setFont(&fonts::Font2);
    _frame.drawString(fitText(_frame, e.type, 308), 6, 56);

    static String lines[MAX_TEXT_LINES];
    const int count = wrapText(_frame, e.text, 308, lines, MAX_TEXT_LINES);
    const int visible = 7;
    if (_tokenScroll > count - visible) _tokenScroll = count > visible ? count - visible : 0;
    _frame.setTextColor(WHITE);
    for (int i = 0; i < visible && _tokenScroll + i < count; i++) {
        _frame.drawString(lines[_tokenScroll + i], 6, 76 + i * 15);
    }
    if (count > visible) {
        _frame.setTextColor(0xA0A0A0u);
        _frame.setTextDatum(lgfx::top_right);
        _frame.drawString(String(_tokenScroll + 1) + "-" +
                              String(min(count, _tokenScroll + visible)) + "/" + String(count),
                          SCREEN_W - 6, 56);
    }
    if (_tokenNote) {
        _frame.setTextDatum(lgfx::middle_center);
        _frame.setTextColor(RED);
        _frame.drawString(_tokenNote, SCREEN_W / 2, 194);
    }
    _frame.setTextDatum(lgfx::middle_center);
    _frame.setFont(&fonts::FreeSans9pt7b);
    button(_frame, foot(0), "BACK", GREY);
    button(_frame, foot(1), "UP", GREY);
    button(_frame, foot(2), "DOWN", GREY);
    button(_frame, foot(3), "PRINT", 0x1F4E8Cu);
}

void Tracker::drawCreature() {
    int cand[MAX_CAND], count;
    const CreatureStep step = creatureStep(cand, &count);
    String title = "Creature";
    const char* name = _cName >= 0 ? _tokens->entry(_cName).name : "";
    switch (step) {
        case CreatureStep::Letter: title = "Creature: first letter"; break;
        case CreatureStep::Name: title = String("Creatures: ") + static_cast<char>(_cLetter); break;
        case CreatureStep::Pt: title = String(name) + ": power/toughness"; break;
        case CreatureStep::Color:
            title = String(name) + (_cPt[0] ? " " : "") + _cPt + ": colour";
            break;
        case CreatureStep::Variants:
            title = String(name) + (_cPt[0] ? " " : "") + _cPt;
            if (_cHue >= 0) title += String(" ") + tokens::hueName(_cHue);
            break;
        case CreatureStep::Card: title = "Creature"; break;
    }
    _frame.setTextColor(WHITE);
    _frame.setTextDatum(lgfx::middle_center);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    _frame.drawString(fitText(_frame, title, 250), SCREEN_W / 2, 16);

    const auto backButton = [&]() {
        _frame.setTextDatum(lgfx::middle_center);
        _frame.setFont(&fonts::FreeSans9pt7b);
        button(_frame, {FOOT_X, FOOT_Y, FOOT_W, FOOT_H}, "BACK", GREY);
    };
    const auto pagedFoot = [&](int total) {
        _frame.setTextDatum(lgfx::middle_center);
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(0xA0A0A0u);
        const int pages = (total + ROWS - 1) / ROWS;
        _frame.drawString(String(_tokenTop / ROWS + 1) + "/" + String(pages > 0 ? pages : 1),
                          SCREEN_W - 26, 16);
        _frame.setFont(&fonts::FreeSans9pt7b);
        button(_frame, foot(0), "BACK", GREY);
        button(_frame, foot(1), "PREV", GREY);
        button(_frame, foot(2), "NEXT", GREY);
        char jump[8];
        snprintf(jump, sizeof(jump), "+%d", PAGE_JUMP);
        button(_frame, foot(3), jump, GREY);
    };
    const auto rowText = [&](const Rect& r, const String& left, const String& right) {
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 6, GREY);
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.setTextDatum(lgfx::middle_left);
        _frame.setTextColor(WHITE);
        _frame.drawString(fitText(_frame, left, right.length() ? 232 : 290), r.x + 8, r.y + r.h / 2);
        _frame.setTextDatum(lgfx::middle_right);
        _frame.setTextColor(YELLOW);
        _frame.drawString(right, r.x + r.w - 8, r.y + r.h / 2);
    };

    switch (step) {
        case CreatureStep::Letter: {
            int shown = 0;
            _frame.setFont(&fonts::FreeSansBold12pt7b);
            for (int c = 'A'; c <= 'Z' + 1; c++) {
                const char letter = c == 'Z' + 1 ? '#' : static_cast<char>(c);
                int firsts[1];
                if (!creatureNames(letter, firsts, 1)) continue;
                const Rect r = gridCell(shown++, 6, 48, 36, 52, 40);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 8, GREY);
                _frame.setTextDatum(lgfx::middle_center);
                _frame.setTextColor(WHITE);
                _frame.drawString(String(letter), r.x + r.w / 2, r.y + r.h / 2);
            }
            backButton();
            break;
        }
        case CreatureStep::Name: {
            int firsts[MAX_NAMES];
            const int n = creatureNames(_cLetter, firsts, MAX_NAMES);
            if (_tokenTop >= n) _tokenTop = 0;
            const int end = _tokens->kindFirst(tokens::Creature) + _tokens->countKind(tokens::Creature);
            for (int i = 0; i < ROWS && _tokenTop + i < n; i++) {
                const int first = firsts[_tokenTop + i];
                int variants = 0;
                for (int k = first;
                     k < end && strcmp(_tokens->entry(k).name, _tokens->entry(first).name) == 0; k++) {
                    variants++;
                }
                rowText(row(i), _tokens->entry(first).name,
                        variants > 1 ? String(variants) : String(_tokens->entry(first).power));
            }
            pagedFoot(n);
            break;
        }
        case CreatureStep::Pt: {
            const char* values[MAX_PT];
            const int n = distinctPt(*_tokens, cand, count, values);
            _frame.setFont(&fonts::FreeSansBold9pt7b);
            for (int i = 0; i < n; i++) {
                const Rect r = gridCell(i, 4, 74, 34, 78, 40);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 8, GREY);
                _frame.setTextDatum(lgfx::middle_center);
                _frame.setTextColor(YELLOW);
                _frame.drawString(values[i][0] ? values[i] : "none", r.x + r.w / 2, r.y + r.h / 2);
            }
            backButton();
            break;
        }
        case CreatureStep::Color: {
            int hues[tokens::HUE_COUNT], n = 0, per[tokens::HUE_COUNT] = {};
            for (int i = 0; i < count; i++) per[tokens::Catalog::hueOf(_tokens->entry(cand[i]))]++;
            for (int h = 0; h < tokens::HUE_COUNT; h++) {
                if (per[h]) hues[n++] = h;
            }
            _frame.setFont(&fonts::FreeSansBold9pt7b);
            for (int i = 0; i < n; i++) {
                const Rect r = gridCell(i, 2, 150, 36, 158, 40);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 8, HUE_COLORS[hues[i]]);
                _frame.drawRoundRect(r.x, r.y, r.w, r.h, 8, WHITE);
                _frame.setTextDatum(lgfx::middle_left);
                _frame.setTextColor(WHITE);
                _frame.drawString(tokens::hueName(hues[i]), r.x + 10, r.y + r.h / 2);
                _frame.setTextDatum(lgfx::middle_right);
                _frame.drawString(String(per[hues[i]]), r.x + r.w - 10, r.y + r.h / 2);
            }
            backButton();
            break;
        }
        case CreatureStep::Variants:
            if (_tokenTop >= count) _tokenTop = 0;
            for (int i = 0; i < ROWS && _tokenTop + i < count; i++) {
                const tokens::Entry& e = _tokens->entry(cand[_tokenTop + i]);
                // Without rules text, the type line is what tells them apart.
                String text = e.text[0] ? String(e.text) : String(e.type);
                text.replace('\n', ' ');
                rowText(row(i), text, e.power);
            }
            pagedFoot(count);
            break;
        case CreatureStep::Card: drawTokenCard(_tokenCard >= 0 ? _tokenCard : cand[0]); break;
    }
}

void Tracker::drawTokens() {
    _frame.setTextColor(WHITE);
    _frame.setTextDatum(lgfx::middle_center);
    if (!_tokens) return;
    if (_tokenStep == TokenStep::Creature) {
        drawCreature();
        return;
    }
    int hues[tokens::HUE_COUNT];

    String title = "TOKENS";
    if (_tokenStep != TokenStep::Kind) title = tokens::kindName(_tokenKind);
    if (_tokenStep == TokenStep::List || _tokenStep == TokenStep::Card) {
        if (tokenHues(hues) > 1) title += String(" - ") + tokens::hueName(_tokenHue);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    _frame.drawString(title, SCREEN_W / 2, 16);

    switch (_tokenStep) {
        case TokenStep::Kind:
            for (int k = 0; k < tokens::KIND_COUNT; k++) {
                const Rect r = row(k);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 6, GREY);
                _frame.setFont(&fonts::FreeSansBold9pt7b);
                _frame.setTextDatum(lgfx::middle_left);
                _frame.drawString(tokens::kindName(k), r.x + 10, r.y + r.h / 2);
                _frame.setTextDatum(lgfx::middle_right);
                _frame.setTextColor(0xA0A0A0u);
                _frame.drawString(String(_tokens->countKind(k)), r.x + r.w - 10, r.y + r.h / 2);
                _frame.setTextColor(WHITE);
            }
            _frame.setTextDatum(lgfx::middle_center);
            _frame.setFont(&fonts::FreeSans9pt7b);
            button(_frame, {FOOT_X, FOOT_Y, FOOT_W, FOOT_H}, "BACK", GREY);
            break;

        case TokenStep::Hue: {
            const int n = tokenHues(hues);
            _frame.setFont(&fonts::FreeSansBold9pt7b);
            for (int i = 0; i < n; i++) {
                const Rect r = gridCell(i, 2, 150, 36, 158, 40);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 8, HUE_COLORS[hues[i]]);
                _frame.drawRoundRect(r.x, r.y, r.w, r.h, 8, WHITE);
                _frame.setTextDatum(lgfx::middle_left);
                _frame.setTextColor(WHITE);
                _frame.drawString(tokens::hueName(hues[i]), r.x + 10, r.y + r.h / 2);
                _frame.setTextDatum(lgfx::middle_right);
                _frame.drawString(String(_tokens->count(_tokenKind, hues[i])), r.x + r.w - 10,
                                  r.y + r.h / 2);
            }
            _frame.setTextDatum(lgfx::middle_center);
            _frame.setFont(&fonts::FreeSans9pt7b);
            button(_frame, {FOOT_X, FOOT_Y, FOOT_W, FOOT_H}, "BACK", GREY);
            break;
        }

        case TokenStep::List: {
            const int total = _tokens->count(_tokenKind, _tokenHue);
            if (_tokenTop >= total) _tokenTop = 0;
            for (int i = 0; i < ROWS && _tokenTop + i < total; i++) {
                const tokens::Entry& e = _tokens->at(_tokenKind, _tokenHue, _tokenTop + i);
                const Rect r = row(i);
                _frame.fillRoundRect(r.x, r.y, r.w, r.h, 6, GREY);
                _frame.setFont(&fonts::FreeSans9pt7b);
                _frame.setTextDatum(lgfx::middle_left);
                _frame.setTextColor(WHITE);
                _frame.drawString(fitText(_frame, e.name, 232), r.x + 8, r.y + r.h / 2);
                _frame.setTextDatum(lgfx::middle_right);
                _frame.setTextColor(YELLOW);
                _frame.drawString(e.power, r.x + r.w - 8, r.y + r.h / 2);
            }
            _frame.setTextDatum(lgfx::middle_center);
            _frame.setFont(&fonts::Font2);
            _frame.setTextColor(0xA0A0A0u);
            const int pages = (total + ROWS - 1) / ROWS;
            _frame.drawString(String(_tokenTop / ROWS + 1) + "/" + String(pages), SCREEN_W - 26, 16);
            _frame.setFont(&fonts::FreeSans9pt7b);
            button(_frame, foot(0), "BACK", GREY);
            button(_frame, foot(1), "PREV", GREY);
            button(_frame, foot(2), "NEXT", GREY);
            char jump[8];
            snprintf(jump, sizeof(jump), "+%d", PAGE_JUMP);
            button(_frame, foot(3), jump, GREY);
            break;
        }

        case TokenStep::Card:
            if (_tokenCard >= 0) drawTokenCard(_tokenCard);
            break;
        case TokenStep::Creature: break;
    }
}

}  // namespace ui
