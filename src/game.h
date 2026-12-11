#pragma once
// Game modes, state and rules. No hardware dependencies. The device screens and
// the web page both ask this file which counters a game has.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace game {

constexpr int MIN_PLAYERS = 2;
constexpr int MAX_PLAYERS = 6;
constexpr int MAX_COMMANDERS = 2;  // two with partner
constexpr int MAX_SOLO_OPPOSING_COMMANDERS = 6;
constexpr int MAX_SOLO_OPPONENTS = 5;
constexpr int MAX_DAMAGE_SOURCES = (MAX_PLAYERS - 1) * MAX_COMMANDERS;
constexpr int LETHAL_COMMANDER_DAMAGE = 21;
constexpr int DECK_LABEL_SIZE = 16;  // short deck name, with its terminator

enum Format { Commander, Standard, Brawl, Oathbreaker, TwoHeaded, FORMAT_COUNT };

enum TaxStyle {
    NoTax,
    PerCommander,  // one per commander, two with partner
    PlaneswalkerAndSpell,
};

struct Rules {
    const char* name;
    int duelLife;  // starting life with two players
    int multiLife;
    int lethalPoison;
    bool commanderDamage;
    bool partner;
    TaxStyle tax;
    int maxSeats;
    bool teams;
};

inline const Rules& rulesFor(int format) {
    static const Rules RULES[FORMAT_COUNT] = {
        // name           duel multi psn  dmg    partner  tax                   seats teams
        {"COMMANDER",       40, 40,  10, true,  true,  PerCommander,         6, false},
        {"STANDARD",        20, 20,  10, false, false, NoTax,                6, false},
        {"BRAWL",           25, 30,  10, false, true,  PerCommander,         6, false},
        {"OATHBREAKER",     20, 20,  10, false, false, PlaneswalkerAndSpell, 6, false},
        {"2-HEADED GIANT",  30, 30,  15, false, false, NoTax,                3, true},
    };
    return RULES[format >= 0 && format < FORMAT_COUNT ? format : Commander];
}

inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// For solo games, what `opponents` counts and how high it can go. 0 means the
// format doesn't need to know.
inline int maxSoloOpponents(int format) {
    if (format == Commander) return MAX_SOLO_OPPOSING_COMMANDERS;
    if (format == Brawl) return MAX_SOLO_OPPONENTS;
    return 0;
}

// `seats` is 1 for a solo tracker.
inline bool validSetup(int format, int seats, int opponents) {
    if (format < 0 || format >= FORMAT_COUNT) return false;
    const Rules& r = rulesFor(format);
    if (seats == 1) {
        if (r.teams) return false;
        const int most = maxSoloOpponents(format);
        return most == 0 || (opponents >= 1 && opponents <= most);
    }
    return seats >= MIN_PLAYERS && seats <= r.maxSeats;
}

constexpr int MAX_START_LIFE = 635;  // 127 steps of 5 fit the one-byte command

// The usual starting life. For solo Commander the number counts commanders, but
// life is 40 either way.
inline int usualLife(int format, int seats, int opponents) {
    const bool duel = seats == 1 ? opponents == 1 : seats == 2;
    return duel ? rulesFor(format).duelLife : rulesFor(format).multiLife;
}

// Every field is an int, or a text block whose size is a multiple of four, so the
// structs have no padding and can be saved and compared as raw bytes. Changing
// the layout means bumping the save version.
struct Player {
    int life = 40;
    int poison = 0;
    int energy = 0;
    int experience = 0;
    int partner = 0;                 // 1 if this player has two commanders
    int casts[MAX_COMMANDERS] = {};  // times each was cast from the command zone
    // Indexed by the attacking player, then by which of their commanders.
    int commanderDamage[MAX_PLAYERS][MAX_COMMANDERS] = {};
    int deckId = 0;                      // in the host board's deck library, 0 = none
    char deck[DECK_LABEL_SIZE] = {};     // what to call that deck on screen

    int commanders() const { return partner ? 2 : 1; }
    int tax(int slot) const { return casts[slot] * 2; }

    // The most damage taken from any one commander.
    int worstCommanderDamage() const {
        int worst = 0;
        for (const auto& attacker : commanderDamage) {
            for (int d : attacker) {
                if (d > worst) worst = d;
            }
        }
        return worst;
    }
};

// One opposing commander that can deal commander damage to a player.
struct DamageSource {
    int from;
    int slot;
};

struct Game {
    int format = Commander;
    int count = 4;      // players or teams on the board; 1 for solo
    int opponents = 0;  // solo only, see maxSoloOpponents()
    int turn = -1;       // whose turn it is, -1 until turns are being tracked
    int firstTurn = -1;  // who went first; a round ends when play gets back here
    int round = 0;
    int turnsPassed = 0;
    int finished = 0;  // 1 once the result has been recorded
    int winner = -1;   // seat, or -1 for a draw (in solo: -1 means lost)
    int startLife = 0;  // chosen when the game began; 0 = the usual for this format
    int monarch = -1;     // seat holding the monarchy, or -1
    int initiative = -1;  // seat holding the initiative, or -1
    int dayNight = 0;     // 0 = neither yet, 1 = day, 2 = night
    Player players[MAX_PLAYERS];

    const Rules& rules() const { return rulesFor(format); }
    bool solo() const { return count == 1; }

    int startingLife() const { return startLife > 0 ? startLife : usualLife(format, count, opponents); }

    // Returns false, changing nothing, if the setup isn't allowed.
    bool start(int newFormat, int seats, int soloOpponents = 0, int chosenLife = 0) {
        if (!validSetup(newFormat, seats, soloOpponents)) return false;
        if (chosenLife < 0 || chosenLife > MAX_START_LIFE) return false;
        format = newFormat;
        startLife = chosenLife;
        count = seats;
        opponents = seats == 1 && maxSoloOpponents(newFormat) ? soloOpponents : 0;
        const int life = startingLife();
        for (Player& p : players) {
            p = Player();
            p.life = life;
        }
        turn = firstTurn = -1;
        round = turnsPassed = finished = 0;
        winner = -1;
        monarch = initiative = -1;
        dayNight = 0;
        if (seats == 1) setTurn(0);  // alone, it is always your turn
        return true;
    }

    // Same players and decks, fresh counters.
    void reset() {
        Player old[MAX_PLAYERS];
        for (int i = 0; i < MAX_PLAYERS; i++) old[i] = players[i];
        start(format, count, opponents, startLife);
        for (int i = 0; i < MAX_PLAYERS; i++) {
            players[i].deckId = old[i].deckId;
            memcpy(players[i].deck, old[i].deck, DECK_LABEL_SIZE);
        }
    }

    void setDeck(int who, int id, const char* label) {
        players[who].deckId = id;
        memset(players[who].deck, 0, DECK_LABEL_SIZE);
        if (label) strncpy(players[who].deck, label, DECK_LABEL_SIZE - 1);
    }

    // ---- turns and rounds

    // Makes it `who`'s turn. The first time, that player also starts round 1.
    void setTurn(int who) {
        if (firstTurn < 0) {
            firstTurn = who;
            round = 1;
        }
        turn = who;
    }

    // Chooses who starts. Only possible before any turn has been passed.
    bool setFirst(int who) {
        if (turnsPassed) return false;
        firstTurn = -1;
        setTurn(who);
        return true;
    }

    // A player's place in the turn order, counted from whoever went first.
    int turnOrder(int who) const { return (who - firstTurn + count) % count; }

    // The next player after `from` going `step` (1 or -1) who is still in.
    int neighbor(int from, int step) const {
        for (int k = 1; k <= count; k++) {
            const int who = ((from + step * k) % count + count) % count;
            if (!outReason(who)) return who;
        }
        return -1;
    }

    bool nextTurn() {
        if (turn < 0) return false;
        const int next = solo() ? 0 : neighbor(turn, 1);
        if (next < 0) return false;
        if (turnOrder(next) <= turnOrder(turn)) round++;
        turn = next;
        turnsPassed++;
        return true;
    }

    // Takes back a turn that was passed by mistake.
    bool previousTurn() {
        if (turn < 0 || !turnsPassed) return false;
        const int previous = solo() ? 0 : neighbor(turn, -1);
        if (previous < 0) return false;
        if (turnOrder(previous) >= turnOrder(turn) && round > 1) round--;
        turn = previous;
        turnsPassed--;
        return true;
    }

    // ---- results

    int aliveCount() const {
        int n = 0;
        for (int i = 0; i < count; i++) n += outReason(i) ? 0 : 1;
        return n;
    }

    // The only player left in a game with opponents, or -1.
    int lastStanding() const {
        if (solo() || aliveCount() != 1) return -1;
        for (int i = 0; i < count; i++) {
            if (!outReason(i)) return i;
        }
        return -1;
    }

    // `who` is the winning seat, or -1 for a draw (solo: 0 won, -1 lost).
    bool finish(int who) {
        if (finished || who < -1 || who >= count) return false;
        finished = 1;
        winner = who;
        return true;
    }

    const char* outReason(int who) const {
        // Derived from the counters, so correcting a mis-tap brings a player back.
        const Player& p = players[who];
        if (rules().commanderDamage && p.worstCommanderDamage() >= LETHAL_COMMANDER_DAMAGE) {
            return "CMDR";
        }
        if (p.poison >= rules().lethalPoison) return "POISON";
        if (p.life <= 0) return "LIFE";
        return nullptr;
    }

    void playerName(int who, char* out, size_t size) const {
        if (solo()) {
            snprintf(out, size, "YOU");
        } else {
            snprintf(out, size, rules().teams ? "TEAM %d" : "P%d", who + 1);
        }
    }

    // Fills `out` (MAX_DAMAGE_SOURCES long) and returns how many there are.
    int damageSources(int who, DamageSource* out) const {
        if (!rules().commanderDamage) return 0;
        int n = 0;
        if (solo()) {
            // There are no opposing players, so their commanders are stored two
            // to an unused attacker index.
            for (int k = 0; k < opponents; k++) {
                out[n++] = {1 + k / MAX_COMMANDERS, k % MAX_COMMANDERS};
            }
            return n;
        }
        for (int from = 0; from < count; from++) {
            if (from == who) continue;
            for (int slot = 0; slot < players[from].commanders(); slot++) {
                out[n++] = {from, slot};
            }
        }
        return n;
    }

    // `narrow` gives a shorter label for small boxes.
    void damageLabel(const DamageSource& s, bool narrow, char* out, size_t size) const {
        if (solo()) {
            snprintf(out, size, "CMDR %d", (s.from - 1) * MAX_COMMANDERS + s.slot + 1);
        } else if (!players[s.from].partner) {
            snprintf(out, size, "CMDR P%d", s.from + 1);
        } else {
            snprintf(out, size, narrow ? "P%d %c" : "P%d CMD %c", s.from + 1, 'A' + s.slot);
        }
    }

    int taxCount(int who) const {
        if (rules().tax == PerCommander) return players[who].commanders();
        return rules().tax == PlaneswalkerAndSpell ? 2 : 0;
    }

    const char* taxLabel(int who, int slot) const {
        if (rules().tax == PlaneswalkerAndSpell) return slot ? "SPELL TAX" : "PW TAX";
        if (!players[who].partner) return "CMDR TAX";
        return slot ? "TAX B" : "TAX A";
    }

    void changeLife(int who, int delta) {
        players[who].life = clampInt(players[who].life + delta, -999, 999);
    }

    void changePoison(int who, int delta) {
        players[who].poison = clampInt(players[who].poison + delta, 0, 99);
    }

    void changeEnergy(int who, int delta) {
        players[who].energy = clampInt(players[who].energy + delta, 0, 99);
    }

    void changeExperience(int who, int delta) {
        players[who].experience = clampInt(players[who].experience + delta, 0, 99);
    }

    // `who` takes the monarchy or the initiative from whoever had it; -1 leaves nobody with it.
    void setMonarch(int who) { monarch = who; }
    void setInitiative(int who) { initiative = who; }

    void changeCasts(int who, int slot, int delta) {
        players[who].casts[slot] = clampInt(players[who].casts[slot] + delta, 0, 49);
    }

    // Commander damage is also damage, so life moves by the same amount.
    void changeCommanderDamage(int who, int from, int slot, int delta) {
        int& dmg = players[who].commanderDamage[from][slot];
        const int next = clampInt(dmg + delta, 0, 99);
        changeLife(who, dmg - next);
        dmg = next;
    }

    // Whether anything has been recorded for this player's second commander.
    bool secondCommanderUsed(int who) const {
        if (players[who].casts[1]) return true;
        if (solo()) return false;  // nobody on the board takes damage from you
        for (const Player& p : players) {
            if (p.commanderDamage[who][1]) return true;
        }
        return false;
    }

    // Turning partner off erases the second commander, as if it was never
    // there: its tax is cleared and the damage it dealt is given back.
    void setPartner(int who, bool on) {
        players[who].partner = on ? 1 : 0;
        if (on) return;
        players[who].casts[1] = 0;
        if (solo()) return;
        for (int i = 0; i < MAX_PLAYERS; i++) changeCommanderDamage(i, who, 1, -99);
    }

    // Forces loaded data into range.
    void sanitize() {
        format = clampInt(format, 0, FORMAT_COUNT - 1);
        count = count == 1 && !rules().teams ? 1 : clampInt(count, MIN_PLAYERS, rules().maxSeats);
        const int most = solo() ? maxSoloOpponents(format) : 0;
        opponents = most ? clampInt(opponents, 1, most) : 0;
        for (Player& p : players) {
            p.life = clampInt(p.life, -999, 999);
            p.poison = clampInt(p.poison, 0, 99);
            p.energy = clampInt(p.energy, 0, 99);
            p.experience = clampInt(p.experience, 0, 99);
            p.partner = p.partner && rules().partner ? 1 : 0;
            for (int& c : p.casts) c = clampInt(c, 0, 49);
            for (auto& attacker : p.commanderDamage) {
                for (int& d : attacker) d = clampInt(d, 0, 99);
            }
            p.deckId = clampInt(p.deckId, 0, 9999);
            p.deck[DECK_LABEL_SIZE - 1] = 0;
            // Keep text printable and safe to put in JSON.
            for (char* c = p.deck; *c; c++) {
                if (*c < 32 || *c > 126 || *c == '"' || *c == '\\') *c = '?';
            }
        }
        if (turn < -1 || turn >= count || firstTurn < 0 || firstTurn >= count) {
            turn = firstTurn = -1;
        }
        round = turn < 0 ? 0 : clampInt(round, 1, 999);
        turnsPassed = turn < 0 ? 0 : clampInt(turnsPassed, 0, 9999);
        finished = finished ? 1 : 0;
        winner = clampInt(winner, -1, count - 1);
        startLife = clampInt(startLife, 0, MAX_START_LIFE);
        monarch = clampInt(monarch, -1, count - 1);
        initiative = clampInt(initiative, -1, count - 1);
        dayNight = clampInt(dayNight, 0, 2);
    }

    // Picks among players still in the game. `random` is any random number.
    int pickPlayer(uint32_t random) const {
        int alive[MAX_PLAYERS];
        int n = 0;
        for (int i = 0; i < count; i++) {
            if (!outReason(i)) alive[n++] = i;
        }
        return n ? alive[random % n] : static_cast<int>(random % count);
    }
};

}  // namespace game
