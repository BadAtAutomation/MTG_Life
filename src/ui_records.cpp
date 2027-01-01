// Turns, results, the log, past games, deck picking and the battery gauge.
#include <Arduino.h>

#include "ui.h"
#include "ui_style.h"

namespace ui {

constexpr int LOG_LINES = 9;
constexpr int GAMES_PER_PAGE = 4;
constexpr int DECKS_PER_PAGE = 4;

// ---------------------------------------------------------------- recording

bool Tracker::assignDeck(int player, int deckId, const char* label, uint16_t source) {
    if (joined() || !_inGame || _game.finished || player < 0 || player >= _game.count) {
        return false;
    }
    const game::Game was = _game;
    _game.setDeck(player, deckId, deckId ? label : "");
    _log.observe(was, _game, source);
    return true;
}

bool Tracker::setPlayerName(int player, const char* name) {
    if (joined() || player < 0 || player >= game::MAX_PLAYERS) return false;
    char* out = _log.names[player];
    memset(out, 0, journal::NAME_SIZE);
    int n = 0;
    for (; name && *name && n < journal::NAME_SIZE - 1; name++) {
        const unsigned char c = *name;
        if (c >= 32 && c <= 126 && c != '"' && c != '\\') out[n++] = c;
    }
    return true;
}

void Tracker::countPlayTime(uint32_t seconds) {
    if (_inGame && !_game.finished && !joined()) _log.playSeconds += seconds;
}

void Tracker::restoreLog(const journal::Journal& saved) { _log = saved; }

void Tracker::startLog() {
    // Player names stay with their seats from one game to the next.
    char names[game::MAX_PLAYERS][journal::NAME_SIZE];
    memcpy(names, _log.names, sizeof(names));
    _log.clear();
    memcpy(_log.names, names, sizeof(names));
    _log.startedAt = _clockSet ? static_cast<uint32_t>(time(nullptr)) : 0;
    _log.add(_game, journal::Started, -1, journal::FROM_BOARD);
}

void Tracker::clockWasSet() {
    _clockSet = true;
    // Work out when the current game began.
    if (_inGame && !_log.startedAt) {
        _log.startedAt = static_cast<uint32_t>(time(nullptr)) - _log.playSeconds;
    }
}

// ---------------------------------------------------------------- battery

void Tracker::drawLinkMarks(int wifiX, int tableX, int y) {
    if (!_link) return;
    const LinkStatus& s = _link->status();
    if (s.wifi) {
        const int cx = wifiX + 9, cy = y + 13;
        _frame.fillCircle(cx, cy - 1, 2, 0x3A9BFFu);
        _frame.fillArc(cx, cy, 5, 6, 225, 315, 0x3A9BFFu);
        _frame.fillArc(cx, cy, 9, 10, 225, 315, 0x3A9BFFu);
    }
    if (s.atTable()) {
        _frame.fillRect(tableX, y, 18, 16, BLACK);
        _frame.fillRect(tableX + 1, y + 8, 14, 6, 0x50D060u);
        _frame.fillRect(tableX + 3, y + 3, 2, 5, 0x50D060u);
        _frame.fillRect(tableX + 11, y + 3, 2, 5, 0x50D060u);
        _frame.fillRect(tableX + 3, y + 10, 2, 2, BLACK);
        _frame.fillRect(tableX + 7, y + 10, 2, 2, BLACK);
    }
}

void Tracker::drawBattery(LovyanGFX& g, int x, int y) {
    if (_batteryPercent < 0) return;
    const bool low = _batteryPercent <= 15 && !_usb;
    const uint32_t color = low ? RED : WHITE;
    g.fillRect(x, y, 56, 16, BLACK);
    g.drawRect(x + 2, y + 3, 20, 10, color);
    g.fillRect(x + 22, y + 6, 2, 4, color);
    const int fill = 16 * _batteryPercent / 100;
    g.fillRect(x + 4, y + 5, fill, 6, low ? RED : 0x50D060u);
    g.setFont(&fonts::Font2);
    g.setTextDatum(lgfx::middle_left);
    g.setTextColor(color);
    // On USB the voltage is the charger's, so don't pretend it is a level.
    g.drawString(_usb ? String("USB") : String(_batteryPercent) + "%", x + 26, y + 8);
    g.setTextDatum(lgfx::middle_center);
}

// ---------------------------------------------------------------- end of game

static Tracker::Rect winnerButton(int index) {
    return {10 + index % 2 * 153, 36 + index / 2 * 42, 147, 38};
}
static const Tracker::Rect END_DRAW{10, 166, 300, 32};
static const Tracker::Rect END_CANCEL{10, FOOT_Y, 147, FOOT_H};
static const Tracker::Rect END_MENU{163, FOOT_Y, 147, FOOT_H};

void Tracker::openEndGame() {
    if (!_inGame || _game.finished) return;
    _confirming = -99;
    _screen = Screen::EndGame;
}

void Tracker::tapEndGame(int x, int y) {
    int choice = -99;
    const int choices = _game.solo() ? 1 : _game.count;
    for (int i = 0; i < choices; i++) {
        if (winnerButton(i).contains(x, y)) choice = i;
    }
    if (END_DRAW.contains(x, y)) choice = -1;
    if (END_CANCEL.contains(x, y)) {
        _screen = Screen::Board;
        return;
    }
    if (END_MENU.contains(x, y)) {
        // Deleting throws the game away without recording it, so it takes a second tap.
        if (_confirming != -2) {
            _confirming = -2;
            return;
        }
        _confirming = -99;
        openSetup();
        return;
    }
    if (choice == -99) return;
    // A second tap on the same choice records it.
    if (_confirming != choice) {
        _confirming = choice;
        return;
    }
    _screen = Screen::Board;
    submit({Command::EndGame, 0, 0, 0, choice, 0});
}

void Tracker::drawEndGame() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString(_game.solo() ? "HOW DID IT END?" : "WHO WON?", SCREEN_W / 2, 18);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    const int choices = _game.solo() ? 1 : _game.count;
    for (int i = 0; i < choices; i++) {
        char name[12];
        _game.playerName(i, name, sizeof(name));
        String text = name;
        if (_game.players[i].deck[0]) text += String(" ") + _game.players[i].deck;
        if (_game.solo()) text = "I WON";
        while (_frame.textWidth(text) > 139 && text.length() > 2) text.remove(text.length() - 1);
        const bool out = _game.outReason(i);
        button(_frame, winnerButton(i), _confirming == i ? "CONFIRM?" : text.c_str(),
               _confirming == i ? 0xA02020u : (out ? GREY : PLAYER_COLORS[i]));
    }
    button(_frame, END_DRAW,
           _confirming == -1 ? "CONFIRM?" : (_game.solo() ? "I LOST" : "DRAW / NO WINNER"),
           _confirming == -1 ? 0xA02020u : GREY);
    button(_frame, END_CANCEL, "BACK TO GAME", GREY);
    button(_frame, END_MENU, _confirming == -2 ? "CONFIRM?" : "DELETE GAME",
           _confirming == -2 ? 0xA02020u : GREY);
}

static const Tracker::Rect RESULT_REMATCH{10, 150, 147, 40};
static const Tracker::Rect RESULT_NEW{163, 150, 147, 40};
static const Tracker::Rect RESULT_BOARD{10, FOOT_Y, 147, FOOT_H};
static const Tracker::Rect RESULT_LOG{163, FOOT_Y, 147, FOOT_H};

void Tracker::tapResult(int x, int y) {
    if (RESULT_REMATCH.contains(x, y)) {
        _screen = Screen::Board;
        submit({Command::Reset, 0, 0, 0, 0, 0});
    } else if (RESULT_NEW.contains(x, y)) {
        openSetup();
    } else if (RESULT_BOARD.contains(x, y)) {
        _screen = Screen::Board;
    } else if (RESULT_LOG.contains(x, y)) {
        _page = 0;
        _screen = Screen::Log;
    }
}

void Tracker::drawResult() {
    String headline = "DRAW";
    char name[12] = "";
    if (_game.winner >= 0) _game.playerName(_game.winner, name, sizeof(name));
    if (_game.winner >= 0) headline = String(name) + " WINS";
    if (_game.solo()) headline = _game.winner >= 0 ? "YOU WON" : "YOU LOST";
    _frame.fillRect(0, 0, SCREEN_W, 76,
                    _game.winner >= 0 ? PLAYER_COLORS[_game.winner] : GREY);
    _frame.setTextColor(YELLOW);
    _frame.setFont(&fonts::FreeSansBold24pt7b);
    _frame.drawString(headline, SCREEN_W / 2, 40);
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSans9pt7b);
    if (_game.winner >= 0 && _game.players[_game.winner].deck[0]) {
        _frame.drawString(_game.players[_game.winner].deck, SCREEN_W / 2, 94);
    }
    String summary = "Round " + String(_game.round);
    if (!joined()) summary += ",  " + String(_log.playSeconds / 60) + " min";
    _frame.drawString(summary, SCREEN_W / 2, 118);
    _frame.setFont(&fonts::Font2);
    _frame.setTextColor(0xA0A0A0u);
    _frame.drawString(joined() ? "Saved on the host board" : "Saved to past games", SCREEN_W / 2,
                      138);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, RESULT_REMATCH, "REMATCH", 0x1F6B3Au);
    button(_frame, RESULT_NEW, "NEW GAME", GREY);
    button(_frame, RESULT_BOARD, "VIEW BOARD", GREY);
    button(_frame, RESULT_LOG, "LOG", GREY);
}

// ---------------------------------------------------------------- log

static const Tracker::Rect FOOT4[4] = {
    {6, FOOT_Y, 74, FOOT_H}, {84, FOOT_Y, 74, FOOT_H},
    {162, FOOT_Y, 74, FOOT_H}, {240, FOOT_Y, 74, FOOT_H}};

void Tracker::tapLog(int x, int y) {
    const int pages = (_log.size + LOG_LINES - 1) / LOG_LINES;
    if (FOOT4[0].contains(x, y) && _page > 0) {
        _page--;
    } else if (FOOT4[1].contains(x, y) && _page + 1 < pages) {
        _page++;
    } else if (FOOT4[2].contains(x, y)) {
        submit({Command::Undo, 0, 0, 0, 0, 0});
        _screen = Screen::Log;  // stay here to show what happened
        _page = 0;
    } else if (FOOT4[3].contains(x, y)) {
        leaveSideScreen();
    }
}

void Tracker::drawLog() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    _frame.drawString("GAME LOG", 110, 15);
    _frame.setFont(&fonts::Font2);
    if (joined()) {
        _frame.setTextColor(WHITE);
        _frame.drawString("The log is kept on the host board.", SCREEN_W / 2, 100);
    } else {
        _frame.setTextDatum(lgfx::middle_left);
        for (int i = 0; i < LOG_LINES; i++) {
            const int index = static_cast<int>(_log.size) - 1 - _page * LOG_LINES - i;
            if (index < 0) break;
            const journal::Entry& e = _log.get(index);
            char text[56], by[8] = "";
            _log.describe(e, _game, text, sizeof(text));
            if (e.source == journal::FROM_PHONE) snprintf(by, sizeof(by), "phone");
            else if (e.source != journal::FROM_BOARD) snprintf(by, sizeof(by), "%04X", e.source);
            char when[12];
            snprintf(when, sizeof(when), "%u:%02u", static_cast<unsigned>(e.at / 60),
                     static_cast<unsigned>(e.at % 60));
            const int y = 40 + i * 17;
            _frame.setTextColor(0x909090u);
            _frame.drawString(when, 4, y);
            _frame.setTextColor(e.type == journal::Out || e.type == journal::Ended ? YELLOW : WHITE);
            _frame.drawString(text, 46, y);
            _frame.setTextColor(0x909090u);
            _frame.setTextDatum(lgfx::middle_right);
            _frame.drawString(by, SCREEN_W - 3, y);
            _frame.setTextDatum(lgfx::middle_left);
        }
        _frame.setTextDatum(lgfx::middle_center);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    const char* const labels[] = {"NEWER", "OLDER", "UNDO", "BACK"};
    for (int i = 0; i < 4; i++) button(_frame, FOOT4[i], labels[i], GREY);
    _frame.setFont(&fonts::Font2);
    _frame.setTextColor(0x909090u);
    _frame.drawString("UNDO takes back the last change", SCREEN_W / 2, 193);
}

// ---------------------------------------------------------------- past games

void Tracker::tapGames(int x, int y) {
    const int total = _archive ? _archive->gameCount() : 0;
    if (FOOT4[0].contains(x, y) && _page > 0) {
        _page--;
    } else if (FOOT4[1].contains(x, y) && (_page + 1) * GAMES_PER_PAGE < total) {
        _page++;
    } else if (FOOT4[3].contains(x, y)) {
        leaveSideScreen();
    }
}

void Tracker::drawGames() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    const int total = _archive ? _archive->gameCount() : 0;
    _frame.drawString("PAST GAMES (" + String(total) + ")", 110, 15);
    if (!total) {
        _frame.setFont(&fonts::Font2);
        _frame.drawString("Finish a game with END GAME to save it.", SCREEN_W / 2, 100);
    }
    for (int i = 0; i < GAMES_PER_PAGE; i++) {
        GameSummary s;
        if (!_archive || !_archive->gameAt(_page * GAMES_PER_PAGE + i, s)) break;
        const int y = 34 + i * 41;
        _frame.fillRoundRect(6, y, SCREEN_W - 12, 38, 5, GREY);
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(YELLOW);
        _frame.drawString(s.title, SCREEN_W / 2, y + 11);
        _frame.setTextColor(WHITE);
        _frame.drawString(s.detail, SCREEN_W / 2, y + 28);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, FOOT4[0], "NEWER", GREY);
    button(_frame, FOOT4[1], "OLDER", GREY);
    button(_frame, FOOT4[3], "BACK", GREY);
}

// ---------------------------------------------------------------- deck picker

static Tracker::Rect deckRow(int i) { return {6, 34 + i * 41, 308, 38}; }

void Tracker::tapDeckPick(int x, int y) {
    const int total = _archive ? _archive->deckCount() : 0;
    for (int i = 0; i < DECKS_PER_PAGE; i++) {
        DeckInfo d;
        if (!deckRow(i).contains(x, y) || !_archive ||
            !_archive->deckAt(_page * DECKS_PER_PAGE + i, d)) {
            continue;
        }
        assignDeck(_selected, d.id, d.label, journal::FROM_BOARD);
        _screen = Screen::Details;
        return;
    }
    if (FOOT4[0].contains(x, y) && _page > 0) {
        _page--;
    } else if (FOOT4[1].contains(x, y) && (_page + 1) * DECKS_PER_PAGE < total) {
        _page++;
    } else if (FOOT4[2].contains(x, y)) {
        assignDeck(_selected, 0, "", journal::FROM_BOARD);
        _screen = Screen::Details;
    } else if (FOOT4[3].contains(x, y)) {
        _screen = Screen::Details;
    }
}

// The picker faces the bottom edge, like the menus.
void Tracker::drawDeckPick() {
    char who[12];
    _game.playerName(_selected, who, sizeof(who));
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    _frame.drawString(String("DECK FOR ") + who, SCREEN_W / 2, 16);
    const int total = _archive ? _archive->deckCount() : 0;
    if (!total) {
        _frame.setFont(&fonts::Font2);
        _frame.drawString("No saved decks yet.", SCREEN_W / 2, 90);
        _frame.drawString("Add them from a phone: PHONES, then Decks.", SCREEN_W / 2, 112);
    }
    for (int i = 0; i < DECKS_PER_PAGE; i++) {
        DeckInfo d;
        if (!_archive || !_archive->deckAt(_page * DECKS_PER_PAGE + i, d)) break;
        const Rect r = deckRow(i);
        const bool current = _game.players[_selected].deckId == d.id;
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 5, current ? 0x1F6B3Au : GREY);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        _frame.setTextColor(YELLOW);
        _frame.drawString(d.label, SCREEN_W / 2, r.y + 11);
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(WHITE);
        _frame.drawString(d.name, SCREEN_W / 2, r.y + 29);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    const char* const labels[] = {"PREV", "NEXT", "NONE", "BACK"};
    for (int i = 0; i < 4; i++) button(_frame, FOOT4[i], labels[i], GREY);
}

}  // namespace ui
