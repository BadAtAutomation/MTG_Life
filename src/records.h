#pragma once
// What the screens need from the board's stored games and decks.
#include <stdint.h>

#include "game.h"
#include "journal.h"

namespace ui {

struct DeckInfo {
    int id;
    char label[game::DECK_LABEL_SIZE];  // short name for the game screen
    char name[40];
};

struct GameSummary {
    char title[40];   // mode and winner
    char detail[40];  // length and deck
};

class Archive {
public:
    virtual ~Archive() = default;
    virtual int deckCount() const = 0;
    virtual bool deckAt(int index, DeckInfo& out) const = 0;
    virtual int gameCount() const = 0;
    virtual bool gameAt(int newestFirst, GameSummary& out) const = 0;
    // Stores a finished game.
    virtual void record(const game::Game& g, const journal::Journal& log) = 0;
};

}  // namespace ui
