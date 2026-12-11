#pragma once
// What happened during the current game: the audit log, who was knocked out
// when, and how long it has been played. No hardware dependencies.
//
// The host board keeps it. It works out what changed by comparing the game
// before and after each change, so it records what really happened.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "game.h"

namespace journal {

constexpr int CAPACITY = 200;      // oldest entries are dropped after this
constexpr uint32_t MERGE_SECONDS = 5;  // quick taps become one entry
constexpr int NAME_SIZE = 12;

enum Type : uint8_t {
    Started, Life, Poison, Tax, Damage, PartnerOn, PartnerOff,
    Turn, TurnUndone, FirstPlayer, Out, BackIn, Ended, Deck,
    Energy, Experience, Monarch, Initiative, DayNight,
    TimerPaused, TimerResumed,
};

// Who made a change. Other values are the ID of a linked board.
constexpr uint16_t FROM_BOARD = 0;
constexpr uint16_t FROM_PHONE = 1;

struct Entry {
    uint32_t at;     // seconds of play
    int16_t delta;   // change; for Out, the reason
    int16_t value;   // total afterwards
    uint16_t round;
    uint16_t source;
    uint8_t type;
    int8_t player;
    int8_t from;     // Damage: attacking seat
    int8_t slot;     // Damage and Tax: which commander
};

constexpr const char* REASONS[] = {"LIFE", "CMDR", "POISON"};

struct Journal {
    uint32_t playSeconds;
    uint32_t startedAt;  // clock time in seconds since 1970, 0 if unknown
    uint16_t size;
    uint16_t next;       // where the next entry goes
    uint32_t dropped;    // entries that fell off the front
    int16_t outRound[game::MAX_PLAYERS];  // round each was knocked out, 0 = still in
    uint8_t outOrder[game::MAX_PLAYERS];  // 1 = out first
    char names[game::MAX_PLAYERS][NAME_SIZE];  // optional player names
    Entry entries[CAPACITY];

    void clear() { memset(this, 0, sizeof(*this)); }

    // 0 is the oldest entry still held.
    const Entry& get(int i) const { return entries[(next + CAPACITY - size + i) % CAPACITY]; }

    // Whether `e` carries straight on from the newest entry: the same counter,
    // changed by the same device, within a few seconds.
    bool mergeable(const Entry& e) const {
        const Entry& last = entries[(next + CAPACITY - 1) % CAPACITY];
        const bool counter = e.type == Life || e.type == Poison || e.type == Tax || e.type == Damage ||
                             e.type == Energy || e.type == Experience;
        return counter && last.type == e.type && last.player == e.player && last.from == e.from &&
               last.slot == e.slot && last.source == e.source && last.round == e.round &&
               e.at - last.at <= MERGE_SECONDS;
    }

    void push(const Entry& e) {
        if (size && mergeable(e)) {
            Entry& last = entries[(next + CAPACITY - 1) % CAPACITY];
            last.delta += e.delta;
            last.value = e.value;
            last.at = e.at;
            if (!last.delta) {  // a mistake that was taken straight back
                next = (next + CAPACITY - 1) % CAPACITY;
                size--;
            }
            return;
        }
        entries[next] = e;
        next = (next + 1) % CAPACITY;
        if (size < CAPACITY) size++;
        else dropped++;
    }

    void add(const game::Game& g, Type type, int player, uint16_t source, int delta = 0,
             int value = 0, int from = -1, int slot = 0) {
        push({playSeconds, static_cast<int16_t>(delta), static_cast<int16_t>(value),
              static_cast<uint16_t>(g.round), source, type, static_cast<int8_t>(player),
              static_cast<int8_t>(from), static_cast<int8_t>(slot)});
    }

    // Adds entries for every difference between two states of the same game.
    void observe(const game::Game& was, const game::Game& now, uint16_t source) {
        for (int i = 0; i < now.count; i++) {
            const game::Player& a = was.players[i];
            const game::Player& b = now.players[i];
            if (a.partner != b.partner) add(now, b.partner ? PartnerOn : PartnerOff, i, source);
            bool damaged = false;
            for (int from = 0; from < game::MAX_PLAYERS; from++) {
                for (int slot = 0; slot < game::MAX_COMMANDERS; slot++) {
                    const int d = b.commanderDamage[from][slot] - a.commanderDamage[from][slot];
                    if (!d) continue;
                    damaged = true;
                    add(now, Damage, i, source, d, b.commanderDamage[from][slot], from, slot);
                }
            }
            // Commander damage already explains its change to life.
            if (a.life != b.life && !damaged) add(now, Life, i, source, b.life - a.life, b.life);
            if (a.poison != b.poison) {
                add(now, Poison, i, source, b.poison - a.poison, b.poison);
            }
            if (a.energy != b.energy) add(now, Energy, i, source, b.energy - a.energy, b.energy);
            if (a.experience != b.experience) {
                add(now, Experience, i, source, b.experience - a.experience, b.experience);
            }
            for (int slot = 0; slot < game::MAX_COMMANDERS; slot++) {
                if (a.casts[slot] != b.casts[slot]) {
                    add(now, Tax, i, source, 2 * (b.casts[slot] - a.casts[slot]), b.tax(slot), -1,
                        slot);
                }
            }
            if (a.deckId != b.deckId) add(now, Deck, i, source, 0, b.deckId);
        }
        if (was.monarch != now.monarch) add(now, Monarch, now.monarch, source);
        if (was.initiative != now.initiative) add(now, Initiative, now.initiative, source);
        if (was.dayNight != now.dayNight) add(now, DayNight, -1, source, 0, now.dayNight);
        if (now.turnsPassed < was.turnsPassed) {
            add(now, TurnUndone, now.turn, source);
        } else if (now.turn != was.turn && now.turnsPassed == 0) {
            add(now, FirstPlayer, now.turn, source);
        } else if (now.turn != was.turn || now.turnsPassed != was.turnsPassed) {
            add(now, Turn, now.turn, source);
        }
        noteEliminations(was, now, source);
        if (now.finished && !was.finished) add(now, Ended, now.winner, source);
    }

    void noteEliminations(const game::Game& was, const game::Game& now, uint16_t source) {
        for (int i = 0; i < now.count; i++) {
            const char* before = was.outReason(i);
            const char* after = now.outReason(i);
            if (!before && after) {
                int reason = 0;
                for (int r = 0; r < 3; r++) {
                    if (!strcmp(after, REASONS[r])) reason = r;
                }
                add(now, Out, i, source, reason);
                int order = 0;
                for (uint8_t o : outOrder) order = o > order ? o : order;
                outOrder[i] = order + 1;
                outRound[i] = now.round > 0 ? now.round : 1;
            } else if (before && !after) {
                add(now, BackIn, i, source);
                for (uint8_t& o : outOrder) {
                    if (outOrder[i] && o > outOrder[i]) o--;
                }
                outOrder[i] = 0;
                outRound[i] = 0;
            }
        }
    }

    // One line of text, such as "P2 life -5 (35)".
    void describe(const Entry& e, const game::Game& g, char* out, size_t space) const {
        char who[12] = "?", other[16] = "?";
        if (e.player >= 0 && e.player < g.count) g.playerName(e.player, who, sizeof(who));
        switch (e.type) {
            case Started: snprintf(out, space, "%s game started", g.rules().name); break;
            case Life: snprintf(out, space, "%s life %+d (%d)", who, e.delta, e.value); break;
            case Poison: snprintf(out, space, "%s poison %+d (%d)", who, e.delta, e.value); break;
            case Tax: snprintf(out, space, "%s tax %+d (%d)", who, e.delta, e.value); break;
            case Damage:
                g.damageLabel({e.from, e.slot}, true, other, sizeof(other));
                snprintf(out, space, "%s %s damage %+d (%d)", who, other, e.delta, e.value);
                break;
            case Energy: snprintf(out, space, "%s energy %+d (%d)", who, e.delta, e.value); break;
            case Experience:
                snprintf(out, space, "%s experience %+d (%d)", who, e.delta, e.value);
                break;
            case Monarch:
                if (e.player < 0) snprintf(out, space, "Nobody is the monarch");
                else snprintf(out, space, "%s is the monarch", who);
                break;
            case Initiative:
                if (e.player < 0) snprintf(out, space, "Nobody has the initiative");
                else snprintf(out, space, "%s has the initiative", who);
                break;
            case DayNight:
                snprintf(out, space, e.value == 1 ? "It becomes day" : e.value == 2 ? "It becomes night"
                                                                                  : "Day/night cleared");
                break;
            case TimerPaused:
                snprintf(out, space, "Turn timer paused at %d:%02d", e.value / 60, e.value % 60);
                break;
            case TimerResumed:
                snprintf(out, space, "Turn timer resumed, paused %d:%02d", e.delta / 60, e.delta % 60);
                break;
            case PartnerOn: snprintf(out, space, "%s partner on", who); break;
            case PartnerOff: snprintf(out, space, "%s partner off", who); break;
            case Turn: snprintf(out, space, "%s's turn, round %u", who, e.round); break;
            case TurnUndone: snprintf(out, space, "Turn undone, back to %s", who); break;
            case FirstPlayer: snprintf(out, space, "%s goes first", who); break;
            case Out:
                snprintf(out, space, "%s is OUT (%s)", who, REASONS[(e.delta % 3 + 3) % 3]);
                break;
            case BackIn: snprintf(out, space, "%s is back in", who); break;
            case Deck: snprintf(out, space, "%s deck %s", who, e.value ? "chosen" : "cleared"); break;
            case Ended:
                if (g.solo()) snprintf(out, space, "Game over: %s", e.player < 0 ? "lost" : "won");
                else if (e.player < 0) snprintf(out, space, "Game over: draw");
                else snprintf(out, space, "Game over: %s wins", who);
                break;
            default: snprintf(out, space, "?"); break;
        }
    }
};

}  // namespace journal
