// The token browser: kind, then colour, then a list of names, then one token.
#include "ui.h"
#include "ui_style.h"

namespace ui {
namespace {

constexpr int ROW_H = 30, ROW_PITCH = 32, ROWS = 5, LIST_TOP = 34;
constexpr int PAGE_JUMP = 25;
constexpr int FOOT_X = 70, FOOT_W = 180;  // the single BACK button
constexpr int MAX_TEXT_LINES = 64;

const uint32_t HUE_COLORS[tokens::HUE_COUNT] = {0x8C8A70u, 0x1F4E8Cu, 0x3A3A3Au, 0x8C2A2Au,
                                               0x1F6B3Au, 0x8A5A12u, 0x606060u};

Tracker::Rect row(int i) { return {6, LIST_TOP + i * ROW_PITCH, 308, ROW_H}; }
// Four buttons along the bottom, as on the log screen.
Tracker::Rect foot(int i) {
    static const int X[4] = {6, 84, 162, 240};
    return {X[i], FOOT_Y, 74, FOOT_H};
}

// Splits text into lines that fit `width`, keeping the writer's line breaks.
int wrapText(LovyanGFX& g, const char* text, int width, String* out, int most) {
    int lines = 0;
    String paragraph;
    const char* p = text;
    while (true) {
        const char* end = strchr(p, '\n');
        paragraph = end ? String(p).substring(0, end - p) : String(p);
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

}  // namespace

void Tracker::openTokens() {
    if (!_tokens) return;
    _tokenStep = TokenStep::Kind;
    _tokenNote = nullptr;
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

void Tracker::tapTokens(int x, int y) {
    if (!_tokens) {
        leaveTokens();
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
                if (!Rect{6 + i % 2 * 158, LIST_TOP + i / 2 * 40, 150, 36}.contains(x, y)) continue;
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
                    _tokenPick = _tokenTop + i;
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
                _tokenStep = TokenStep::List;
            } else if (foot(1).contains(x, y)) {
                if (_tokenScroll > 0) _tokenScroll--;
            } else if (foot(2).contains(x, y)) {
                _tokenScroll++;  // drawing keeps it in range
            } else if (foot(3).contains(x, y)) {
                _tokenNote = "Printer not set up yet";
            }
            break;
    }
}

void Tracker::drawTokens() {
    _frame.setTextColor(WHITE);
    _frame.setTextDatum(lgfx::middle_center);
    if (!_tokens) return;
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
                const Rect r{6 + i % 2 * 158, LIST_TOP + i / 2 * 40, 150, 36};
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

        case TokenStep::Card: {
            const tokens::Entry& e = _tokens->at(_tokenKind, _tokenHue, _tokenPick);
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
            break;
        }
    }
}

}  // namespace ui
