// Dice, a coin and a random player, for settling things at the table. The results stay on
// this board; nothing is sent to the others.
#include <Arduino.h>

#include "ui.h"
#include "ui_style.h"

namespace ui {

enum DiceButton { COIN, D6, TWO_D6, D10, D20, PLAYER, DICE_BUTTONS };
static const char* const DICE_LABELS[DICE_BUTTONS] = {"COIN", "D6", "2 x D6", "D10", "D20", "PLAYER"};
static const uint32_t DICE_COLORS[DICE_BUTTONS] = {0x8A6D00u, 0x1F4E8Cu, 0x1F4E8Cu,
                                                   0x1F6B3Au, 0x7A2A8Cu, 0xA05020u};

static Tracker::Rect diceRect(int i) { return {8 + i % 3 * 106, 112 + i / 3 * 44, 100, 38}; }
static const Tracker::Rect DICE_BACK{70, FOOT_Y, 180, FOOT_H};

static int roll(int sides) { return 1 + static_cast<int>(esp_random() % sides); }

void Tracker::openDice() {
    _diceText[0] = 0;
    _diceNote[0] = 0;
    _diceRolls = 0;
    _screen = Screen::Dice;
}

void Tracker::tapDice(int x, int y) {
    if (DICE_BACK.contains(x, y)) {
        _screen = Screen::Menu;
        return;
    }
    for (int i = 0; i < DICE_BUTTONS; i++) {
        if (!diceRect(i).contains(x, y)) continue;
        _diceRolls++;
        _diceNote[0] = 0;
        switch (i) {
            case COIN: snprintf(_diceText, sizeof(_diceText), "%s", roll(2) == 1 ? "HEADS" : "TAILS"); break;
            case D6: snprintf(_diceText, sizeof(_diceText), "%d", roll(6)); break;
            case TWO_D6: {
                const int a = roll(6), b = roll(6);
                snprintf(_diceText, sizeof(_diceText), "%d", a + b);
                snprintf(_diceNote, sizeof(_diceNote), "%d + %d", a, b);
                break;
            }
            case D10: snprintf(_diceText, sizeof(_diceText), "%d", roll(10)); break;
            case D20: snprintf(_diceText, sizeof(_diceText), "%d", roll(20)); break;
            case PLAYER:
                _game.playerName(_game.pickPlayer(esp_random()), _diceText, sizeof(_diceText));
                snprintf(_diceNote, sizeof(_diceNote), "still in the game");
                break;
        }
        return;
    }
}

void Tracker::drawDice() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString("DICE AND COIN", SCREEN_W / 2, 18);
    _frame.drawRoundRect(8, 34, 304, 70, 8, 0x606060u);
    if (_diceText[0]) {
        _frame.setFont(&fonts::FreeSansBold24pt7b);
        _frame.setTextColor(YELLOW);
        _frame.drawString(_diceText, SCREEN_W / 2, _diceNote[0] ? 61 : 69);
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(0xB0B0B0u);
        if (_diceNote[0]) _frame.drawString(_diceNote, SCREEN_W / 2, 92);
        _frame.drawString(String("roll ") + String(_diceRolls), 34, 44);
    } else {
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.setTextColor(0xB0B0B0u);
        _frame.drawString("Tap one to roll it", SCREEN_W / 2, 69);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    for (int i = 0; i < DICE_BUTTONS; i++) {
        button(_frame, diceRect(i), DICE_LABELS[i], DICE_COLORS[i]);
    }
    button(_frame, DICE_BACK, "BACK", GREY);
}

}  // namespace ui
