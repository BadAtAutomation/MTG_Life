// Checks the game rules on the chip and reports over USB serial.
#include <Arduino.h>

#include "../src/battery.h"
#include "../src/decks.h"
#include "../src/game.h"
#include "../src/journal.h"
#include "../src/protocol.h"
#include "../src/settings.h"
#include "../src/tapwake.h"
#include "../src/tokens.h"
#include "../src/tokencard.h"

using namespace game;

static int checks = 0;
static String failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        checks++;                                                                \
        if (!(cond)) failures += "  line " + String(__LINE__) + ": " #cond "\n"; \
    } while (0)

static Game g;

static String out(int who) {
    const char* reason = g.outReason(who);
    return reason ? reason : "";
}

static String name(int who) {
    char text[12];
    g.playerName(who, text, sizeof(text));
    return text;
}

static String damageName(int who, int index, bool narrow = false) {
    DamageSource s[MAX_DAMAGE_SOURCES];
    g.damageSources(who, s);
    char text[16];
    g.damageLabel(s[index], narrow, text, sizeof(text));
    return text;
}

static int sourceCount(int who) {
    DamageSource s[MAX_DAMAGE_SOURCES];
    return g.damageSources(who, s);
}

static void commanderChecks() {
    CHECK(g.start(Commander, 4));
    CHECK(g.count == 4 && !g.solo());
    CHECK(g.players[0].life == 40);
    CHECK(out(0) == "");

    // Life: out at zero, back in after a correction.
    g.changeLife(0, -40);
    CHECK(out(0) == "LIFE");
    g.changeLife(0, 1);
    CHECK(out(0) == "");

    // Commander damage lowers life, and undoing it gives the life back.
    g.start(Commander, 4);
    g.changeCommanderDamage(0, 1, 0, 5);
    CHECK(g.players[0].commanderDamage[1][0] == 5);
    CHECK(g.players[0].life == 35);
    g.changeCommanderDamage(0, 1, 0, -1);
    CHECK(g.players[0].life == 36);

    // Removing damage that isn't there must not add life.
    g.changeCommanderDamage(0, 2, 0, -1);
    CHECK(g.players[0].commanderDamage[2][0] == 0);
    CHECK(g.players[0].life == 36);

    // 21 from one commander is lethal; 20 each from two is not.
    g.start(Commander, 4);
    g.changeLife(0, 20);
    g.changeCommanderDamage(0, 1, 0, 20);
    g.changeCommanderDamage(0, 2, 0, 20);
    CHECK(out(0) == "");
    g.changeCommanderDamage(0, 2, 0, 1);
    CHECK(out(0) == "CMDR");

    // Poison.
    g.start(Commander, 4);
    g.changePoison(1, 9);
    CHECK(out(1) == "");
    g.changePoison(1, 1);
    CHECK(out(1) == "POISON");
    g.changePoison(1, -20);
    CHECK(g.players[1].poison == 0);

    // Commander tax is 2 per earlier cast.
    g.changeCasts(0, 0, 1);
    g.changeCasts(0, 0, 1);
    CHECK(g.players[0].tax(0) == 4);
    g.changeCasts(0, 0, -5);
    CHECK(g.players[0].tax(0) == 0);
    CHECK(g.taxCount(0) == 1);
    CHECK(String(g.taxLabel(0, 0)) == "CMDR TAX");

    // Partner commanders have separate damage and tax.
    g.start(Commander, 4);
    CHECK(sourceCount(0) == 3);
    g.setPartner(1, true);
    CHECK(sourceCount(0) == 4);
    CHECK(sourceCount(1) == 3);
    CHECK(damageName(0, 0) == "P2 CMD A");
    CHECK(damageName(0, 1, true) == "P2 B");
    CHECK(damageName(0, 2) == "CMDR P3");
    CHECK(g.taxCount(1) == 2);
    CHECK(String(g.taxLabel(1, 1)) == "TAX B");
    g.changeCommanderDamage(0, 1, 0, 20);
    g.changeCommanderDamage(0, 1, 1, 19);
    CHECK(g.players[0].life == 1);
    CHECK(out(0) == "");
    g.changeLife(0, 40);
    g.changeCommanderDamage(0, 1, 1, 2);
    CHECK(out(0) == "CMDR");
    g.changeCasts(1, 0, 1);
    g.changeCasts(1, 1, 2);
    CHECK(g.players[1].tax(0) == 2);
    CHECK(g.players[1].tax(1) == 4);

    // Turning partner off erases only the second commander and returns its damage.
    CHECK(g.secondCommanderUsed(1));
    CHECK(!g.secondCommanderUsed(0));
    g.setPartner(1, false);
    CHECK(g.players[0].commanderDamage[1][0] == 20);
    CHECK(g.players[0].commanderDamage[1][1] == 0);
    CHECK(g.players[0].life == 60);  // 39 plus the 21 given back
    CHECK(out(0) == "");
    CHECK(g.players[1].tax(0) == 2);
    CHECK(g.players[1].tax(1) == 0);
    CHECK(!g.secondCommanderUsed(1));

    // The first-player draw skips players who are out.
    g.start(Commander, 3);
    g.changeLife(1, -40);
    for (uint32_t r = 0; r < 20; r++) CHECK(g.pickPlayer(r) != 1);

    // Reset clears everything but keeps the setup.
    g.changeCommanderDamage(0, 1, 0, 7);
    g.reset();
    CHECK(g.count == 3 && g.format == Commander);
    CHECK(g.players[0].life == 40);
    CHECK(g.players[0].worstCommanderDamage() == 0);
    CHECK(out(1) == "");
}

static void otherModeChecks() {
    // Standard: 20 life, poison only.
    CHECK(g.start(Standard, 2));
    CHECK(g.players[1].life == 20);
    CHECK(sourceCount(0) == 0);
    CHECK(g.taxCount(0) == 0);
    CHECK(!g.rules().partner);
    CHECK(name(1) == "P2");
    g.changePoison(0, 10);
    CHECK(out(0) == "POISON");

    // A chosen starting life replaces the usual one and survives a reset.
    CHECK(g.start(Commander, 4, 0, 30));
    CHECK(g.players[2].life == 30 && g.startLife == 30);
    g.changeLife(2, -7);
    g.reset();
    CHECK(g.players[2].life == 30);
    CHECK(g.start(Commander, 4));
    CHECK(g.players[0].life == 40 && g.startLife == 0);
    CHECK(!g.start(Commander, 4, 0, -5));
    CHECK(!g.start(Commander, 4, 0, 700));
    CHECK(game::usualLife(Brawl, 2, 0) == 25 && game::usualLife(Brawl, 1, 1) == 25);
    CHECK(game::usualLife(Brawl, 1, 3) == 30);

    // Brawl: 25 life in a duel, 30 with more, tax but no commander damage.
    CHECK(g.start(Brawl, 2));
    CHECK(g.players[0].life == 25);
    CHECK(g.start(Brawl, 4));
    CHECK(g.players[3].life == 30);
    CHECK(sourceCount(0) == 0);
    CHECK(g.taxCount(0) == 1);
    g.changeLife(0, -9);
    g.reset();
    CHECK(g.players[0].life == 30);

    // Oathbreaker: 20 life with planeswalker and signature spell taxes.
    CHECK(g.start(Oathbreaker, 4));
    CHECK(g.players[0].life == 20);
    CHECK(sourceCount(0) == 0);
    CHECK(g.taxCount(0) == 2);
    CHECK(String(g.taxLabel(0, 0)) == "PW TAX");
    CHECK(String(g.taxLabel(0, 1)) == "SPELL TAX");

    // Two-Headed Giant: teams share 30 life and lose at 15 poison.
    CHECK(g.start(TwoHeaded, 2));
    CHECK(g.players[0].life == 30);
    CHECK(name(0) == "TEAM 1");
    g.changePoison(0, 14);
    CHECK(out(0) == "");
    g.changePoison(0, 1);
    CHECK(out(0) == "POISON");
    CHECK(sourceCount(0) == 0);

    // Not allowed setups change nothing.
    CHECK(!g.start(TwoHeaded, 4));
    CHECK(!g.start(TwoHeaded, 1));
    CHECK(!g.start(Commander, 7));
    CHECK(!g.start(Commander, 1, 0));
    CHECK(!g.start(Commander, 1, 7));
    CHECK(!g.start(Brawl, 1, 6));
    CHECK(!g.start(FORMAT_COUNT, 4));
    CHECK(!g.start(-1, 4));
    CHECK(g.format == TwoHeaded && g.count == 2 && g.players[0].poison == 15);
}

static void soloChecks() {
    CHECK(g.start(Commander, 1, 5));
    CHECK(g.solo() && g.players[0].life == 40);
    CHECK(name(0) == "YOU");
    CHECK(sourceCount(0) == 5);
    CHECK(damageName(0, 0) == "CMDR 1");
    CHECK(damageName(0, 4) == "CMDR 5");

    // Each opposing commander is counted separately.
    DamageSource s[MAX_DAMAGE_SOURCES];
    g.damageSources(0, s);
    g.changeCommanderDamage(0, s[0].from, s[0].slot, 20);
    g.changeCommanderDamage(0, s[1].from, s[1].slot, 19);
    CHECK(g.players[0].life == 1 && out(0) == "");
    g.changeLife(0, 10);
    g.changeCommanderDamage(0, s[1].from, s[1].slot, 2);
    CHECK(out(0) == "CMDR");

    // Your own partner only adds a tax, and removing it keeps damage taken.
    g.setPartner(0, true);
    CHECK(g.taxCount(0) == 2);
    CHECK(sourceCount(0) == 5);
    CHECK(!g.secondCommanderUsed(0));
    g.changeCasts(0, 1, 1);
    CHECK(g.secondCommanderUsed(0));
    const int life = g.players[0].life;
    g.setPartner(0, false);
    CHECK(g.players[0].life == life);
    CHECK(g.players[0].casts[1] == 0);

    g.reset();
    CHECK(g.solo() && g.opponents == 5 && g.players[0].life == 40);

    // Solo life depends on the format, and for Brawl on the opponents.
    CHECK(g.start(Brawl, 1, 1));
    CHECK(g.players[0].life == 25);
    CHECK(g.start(Brawl, 1, 3));
    CHECK(g.players[0].life == 30);
    CHECK(g.start(Standard, 1, 4));
    CHECK(g.players[0].life == 20 && g.opponents == 0);
    CHECK(g.start(Oathbreaker, 1));
    CHECK(g.players[0].life == 20);
}

static void savedDataChecks() {
    // Out-of-range saved data is forced back into range.
    g.start(Commander, 4);
    g.count = 99;
    g.players[0].life = 100000;
    g.players[0].poison = -5;
    g.players[0].partner = 7;
    g.sanitize();
    CHECK(g.count == 6);
    CHECK(g.players[0].life == 999);
    CHECK(g.players[0].poison == 0);
    CHECK(g.players[0].partner == 1);

    g.format = 42;
    g.sanitize();
    CHECK(g.format == FORMAT_COUNT - 1);
    CHECK(g.count == 3);            // Two-Headed Giant allows at most 3 teams
    CHECK(g.players[0].partner == 0);  // and has no partners

    g.start(Commander, 1, 2);
    g.opponents = 0;
    g.sanitize();
    CHECK(g.solo() && g.opponents == 1);
}

// Energy, experience, the monarch, the initiative and day/night.
static void extraChecks() {
    Game g;
    g.start(Commander, 4);
    g.changeEnergy(1, 5);
    g.changeEnergy(1, -9);
    CHECK(g.players[1].energy == 0);  // never below zero
    g.changeEnergy(1, 500);
    CHECK(g.players[1].energy == 99);
    g.changeExperience(2, 3);
    CHECK(g.players[2].experience == 3);
    g.setMonarch(2);
    g.setInitiative(3);
    g.dayNight = 1;
    // Counters and markers don't knock anyone out.
    CHECK(out(1) == "" && out(2) == "");

    // A new game and a reset clear them all.
    Game was = g;
    g.reset();
    CHECK(g.players[1].energy == 0 && g.players[2].experience == 0);
    CHECK(g.monarch == -1 && g.initiative == -1 && g.dayNight == 0);
    g = was;
    g.start(Standard, 3);
    CHECK(g.monarch == -1 && g.dayNight == 0 && g.players[1].energy == 0);

    // Loaded data is forced into range, and a holder who is not seated is dropped.
    g.start(Commander, 3);
    g.monarch = 5;
    g.initiative = -7;
    g.dayNight = 9;
    g.players[0].energy = 400;
    g.players[0].experience = -3;
    g.sanitize();
    CHECK(g.monarch == 2 && g.initiative == -1 && g.dayNight == 2);
    CHECK(g.players[0].energy == 99 && g.players[0].experience == 0);

    // The log says what happened.
    journal::Journal log{};
    log.clear();
    Game after = g;
    after.changeEnergy(1, 4);
    after.setMonarch(1);
    after.dayNight = 1;
    log.observe(g, after, journal::FROM_BOARD);
    char text[56];
    bool energy = false, monarch = false, day = false;
    for (int i = 0; i < log.size; i++) {
        log.describe(log.get(i), after, text, sizeof(text));
        if (strstr(text, "energy +4")) energy = true;
        if (strstr(text, "is the monarch")) monarch = true;
        if (strstr(text, "becomes day")) day = true;
    }
    CHECK(energy);
    CHECK(monarch);
    CHECK(day);
    CHECK(log.size == 3);
}

// The messages linked boards exchange.
static void protocolChecks() {
    ui::Shared sent{0xDEADBEEF, true, 513, 2, game::Game()};
    sent.game.start(Commander, 6);
    sent.game.setPartner(3, true);
    sent.game.changeLife(0, -52);  // negative life must survive the trip
    sent.game.changeCommanderDamage(5, 3, 1, 17);
    sent.game.changePoison(4, 99);
    sent.game.changeCasts(3, 1, 49);
    sent.game.changeEnergy(2, 42);
    sent.game.changeExperience(1, 7);
    sent.game.setMonarch(4);
    sent.game.setInitiative(5);
    sent.game.dayNight = 2;

    uint8_t data[wire::STATE_SIZE];
    CHECK(wire::encodeState(data, sent) == wire::STATE_SIZE);
    CHECK(wire::STATE_SIZE + 3 <= 255);  // fits in one packet
    ui::Shared got{};
    CHECK(wire::decodeState(data, sizeof(data), got));
    CHECK(got.gameId == 0xDEADBEEF && got.inGame && got.pickCount == 513 && got.picked == 2);
    CHECK(got.game.players[0].life == -12);
    CHECK(memcmp(&got.game, &sent.game, sizeof(Game)) == 0);
    CHECK(got.game.players[2].energy == 42 && got.game.players[1].experience == 7);
    CHECK(got.game.monarch == 4 && got.game.initiative == 5 && got.game.dayNight == 2);
    sent.game.setMonarch(-1);
    sent.game.setInitiative(-1);
    sent.game.dayNight = 0;
    wire::encodeState(data, sent);
    CHECK(wire::decodeState(data, sizeof(data), got));
    CHECK(got.game.monarch == -1 && got.game.initiative == -1 && got.game.dayNight == 0);
    sent.game.setMonarch(4);  // put it back for the checks below
    sent.game.setInitiative(5);
    sent.game.dayNight = 2;
    wire::encodeState(data, sent);
    CHECK(wire::decodeState(data, sizeof(data), got));

    // Short, foreign or wrong-version messages are refused.
    CHECK(!wire::decodeState(data, sizeof(data) - 1, got));
    data[1] = wire::VERSION + 1;
    CHECK(!wire::decodeState(data, sizeof(data), got));
    data[1] = wire::VERSION;
    data[11] = 200;  // player count out of range
    data[9] = 100;   // nobody has that seat
    CHECK(wire::decodeState(data, sizeof(data), got));
    CHECK(got.game.count == 6 && got.picked == -1);

    const ui::Command command{ui::Command::Life, 5, 3, 1, -10, 0x01020304};
    uint8_t packet[wire::COMMAND_SIZE];
    CHECK(wire::encodeCommand(packet, command) == wire::COMMAND_SIZE);
    ui::Command back{};
    CHECK(wire::decodeCommand(packet, sizeof(packet), back));
    CHECK(back.type == ui::Command::Life && back.player == 5 && back.from == 3);
    CHECK(back.slot == 1 && back.value == -10 && back.gameId == 0x01020304);
    CHECK(!wire::decodeCommand(packet, 4, back));
    packet[2] = ui::Command::TYPE_COUNT;
    CHECK(!wire::decodeCommand(packet, sizeof(packet), back));

    uint8_t hello[wire::HELLO_SIZE];
    wire::encodeHello(hello, 0xF0E3);
    CHECK(hello[0] == wire::HELLO && wire::get16(hello + 2) == 0xF0E3);
}

static void settingsChecks() {
    using namespace settings;
    Settings c;
    CHECK(c.brightness() == 200);
    CHECK(c.dimBrightness() == 30);
    CHECK(c.dimAfterMs() == 120000);
    CHECK(c.autoOffMs() == 1800000);
    CHECK(!c.lowPower());
    CHECK(c.wakeByTaps() && !c.wakeByButton());  // taps turn the board on unless changed
    c.next(TurnOn);
    CHECK(!c.wakeByTaps() && c.wakeByButton());
    c.next(TurnOn);
    CHECK(c.wakeByTaps() && c.wakeByButton());
    c.next(TurnOn);

    // Each setting cycles through its choices and back to the start.
    for (int item = 0; item < ITEM_COUNT; item++) {
        Settings s;
        for (int i = 0; i < option(item).count; i++) s.next(item);
        CHECK(s.choice[item] == option(item).fallback);
    }

    // "Never" means no time limit.
    c.choice[DimAfter] = 4;
    c.choice[AutoOff] = 0;
    CHECK(c.dimAfterMs() == 0 && c.autoOffMs() == 0);

    // Low power caps brightness and always dims, without changing the choices.
    c.choice[LowPower] = 1;
    c.choice[Brightness] = 3;
    CHECK(c.brightness() == LOW_POWER_BRIGHTNESS);
    CHECK(c.dimAfterMs() == LOW_POWER_DIM_AFTER_MS);
    c.choice[Brightness] = 0;
    CHECK(c.brightness() == 60);  // already lower than the cap
    c.choice[DimTo] = 2;
    CHECK(c.dimBrightness() == 60);  // dimming never brightens
    c.choice[DimTo] = 3;
    CHECK(c.dimBrightness() == 0);  // screen off
    c.choice[LowPower] = 0;
    CHECK(c.dimAfterMs() == 0 && c.choice[Brightness] == 0);

    c.choice[Brightness] = 99;
    c.choice[DimAfter] = -1;
    c.sanitize();
    CHECK(c.choice[Brightness] == 2 && c.choice[DimAfter] == 2);
}

// A made-up touch line: alternating milliseconds touched and not touched,
// starting with the touch that woke the board. Pulsed mode toggles the line
// while the finger is down.
static tapwake::Result play(std::initializer_list<int> phases, int& taps, bool pulsed = false) {
    tapwake::Counter c;
    tapwake::start(c);
    bool finger = true;
    for (int length : phases) {
        for (int i = 0; i < length; i++) {
            const bool low = finger && (!pulsed || i % 12 < 3);
            const tapwake::Result r = tapwake::step(c, low);
            if (r != tapwake::Counting) {
                taps = c.taps;
                return r;
            }
        }
        finger = !finger;
    }
    for (int i = 0; i < 5000; i++) {  // then nobody touches it
        const tapwake::Result r = tapwake::step(c, false);
        if (r != tapwake::Counting) {
            taps = c.taps;
            return r;
        }
    }
    taps = c.taps;
    return tapwake::Counting;
}

static void tapChecks() {
    using namespace tapwake;
    int taps = 0;
    // touch, gap, touch, gap, touch (milliseconds)
    CHECK(play({90, 150, 90, 150, 90}, taps) == Accepted && taps == 3);
    CHECK(play({60, 70, 60, 70, 60}, taps) == Accepted && taps == 3);        // quick
    CHECK(play({200, 700, 200, 700, 200}, taps) == Accepted && taps == 3);   // slow
    CHECK(play({1, 100, 80, 100, 80}, taps) == Accepted && taps == 3);       // wake tap already over
    CHECK(play({90, 150, 90, 150, 90}, taps, true) == Accepted && taps == 3);  // pulsed line

    // Too few taps leave the board off.
    CHECK(play({90}, taps) == Rejected && taps == 1);
    CHECK(play({90, 150, 90}, taps) == Rejected && taps == 2);
    CHECK(play({90, 150, 90}, taps, true) == Rejected && taps == 2);

    // Too slow, or a flicker within one touch.
    CHECK(play({90, 900, 90, 150, 90}, taps) == Rejected && taps == 1);
    CHECK(play({90, 150, 90, 900, 90}, taps) == Rejected && taps == 2);
    CHECK(play({30, 20, 30, 20, 30}, taps) == Rejected && taps == 1);

    // Something resting on the screen never turns it on.
    CHECK(play({3000}, taps) == Rejected && taps == 1);
    CHECK(play({90, 150, 3000}, taps) == Rejected && taps == 2);
    CHECK(play({90, 150, 90, 150, 3000}, taps) == Rejected && taps == 3);
}

static void turnChecks() {
    CHECK(g.start(Commander, 4));
    CHECK(g.turn == -1 && g.round == 0);
    CHECK(!g.nextTurn() && !g.previousTurn());
    CHECK(g.setFirst(2));  // player 3 starts
    CHECK(g.turn == 2 && g.round == 1);
    CHECK(g.setFirst(1) && g.firstTurn == 1);  // can change before any turn passes
    g.setFirst(2);
    CHECK(g.nextTurn() && g.turn == 3 && g.round == 1);
    CHECK(!g.setFirst(0));  // too late to change who went first
    CHECK(g.nextTurn() && g.turn == 0 && g.round == 1);
    CHECK(g.nextTurn() && g.turn == 1 && g.round == 1);
    CHECK(g.nextTurn() && g.turn == 2 && g.round == 2);  // back to the starter

    // Undo goes back a turn, and a round when needed.
    CHECK(g.previousTurn() && g.turn == 1 && g.round == 1);
    CHECK(g.nextTurn() && g.turn == 2 && g.round == 2);

    // Eliminated players are skipped, even the one who went first.
    g.changeLife(3, -40);
    CHECK(g.nextTurn() && g.turn == 0 && g.round == 2);
    g.changeLife(2, -40);
    CHECK(g.nextTurn() && g.turn == 1 && g.round == 2);
    CHECK(g.nextTurn() && g.turn == 0 && g.round == 3);  // passing the empty first seat
    CHECK(g.previousTurn() && g.turn == 1 && g.round == 2);
    CHECK(g.lastStanding() == -1);
    g.changePoison(0, 10);
    CHECK(g.lastStanding() == 1);
    CHECK(g.nextTurn() && g.turn == 1 && g.round == 3);  // alone: each pass is a round

    CHECK(!g.finish(4) && !g.finish(-2));
    CHECK(g.finish(1) && g.finished && g.winner == 1);
    CHECK(!g.finish(0));  // only once

    // A rematch keeps decks and clears the rest.
    g.setDeck(1, 7, "Atraxa");
    g.reset();
    CHECK(!g.finished && g.winner == -1 && g.turn == -1 && g.round == 0);
    CHECK(g.players[1].deckId == 7 && String(g.players[1].deck) == "Atraxa");
    g.setDeck(1, 8, "A name that is far too long to fit");
    CHECK(strlen(g.players[1].deck) == DECK_LABEL_SIZE - 1);
    g.start(Commander, 4);
    CHECK(g.players[1].deckId == 0 && !g.players[1].deck[0]);

    // Solo: it is always your turn, and each pass is a new round.
    g.start(Standard, 1);
    CHECK(g.turn == 0 && g.round == 1);
    CHECK(g.nextTurn() && g.nextTurn() && g.round == 3);
    CHECK(g.previousTurn() && g.round == 2);
    CHECK(g.finish(-1) && g.winner == -1);
}

static journal::Journal theLog;

static String line(int i) {
    char text[64];
    theLog.describe(theLog.get(i), g, text, sizeof(text));
    return text;
}

// Applies a change the way the host does: remember, change, compare.
template <typename F>
static void record(uint16_t source, F change) {
    const Game was = g;
    change();
    theLog.observe(was, g, source);
}

static void journalChecks() {
    theLog.clear();
    g.start(Commander, 4);
    record(0, [] { g.setFirst(0); });
    CHECK(theLog.size == 1 && line(0) == "P1 goes first");

    record(0, [] { g.changeLife(1, -1); });
    theLog.playSeconds = 3;
    record(0, [] { g.changeLife(1, -1); });
    CHECK(theLog.size == 2 && line(1) == "P2 life -2 (38)");  // quick taps merge
    record(1, [] { g.changeLife(1, -1); });
    CHECK(theLog.size == 3);  // a different source is a separate entry
    theLog.playSeconds = 20;
    record(1, [] { g.changeLife(1, -1); });
    CHECK(theLog.size == 4);  // so is a later tap

    // A mistake taken straight back leaves nothing behind.
    record(0, [] { g.changePoison(2, 1); });
    CHECK(theLog.size == 5 && line(4) == "P3 poison +1 (1)");
    record(0, [] { g.changePoison(2, -1); });
    CHECK(theLog.size == 4);

    record(0, [] { g.changeCommanderDamage(3, 0, 0, 1); });
    CHECK(theLog.size == 5 && line(4) == "P4 CMDR P1 damage +1 (1)");  // not a second life line
    record(0, [] { g.changeCasts(0, 0, 1); });
    CHECK(line(5) == "P1 tax +2 (2)");
    record(0, [] { g.nextTurn(); });
    CHECK(line(6) == "P2's turn, round 1");
    record(0, [] { g.previousTurn(); });
    CHECK(line(7) == "Turn undone, back to P1");

    // Eliminations are noted with their order and round, and can be undone.
    record(0, [] { g.changeLife(2, -40); });
    CHECK(line(theLog.size - 1) == "P3 is OUT (LIFE)");
    record(0, [] { g.changePoison(3, 10); });
    CHECK(theLog.outOrder[2] == 1 && theLog.outOrder[3] == 2 && theLog.outRound[3] == 1);
    record(0, [] { g.changeLife(2, 1); });
    CHECK(line(theLog.size - 1) == "P3 is back in");
    CHECK(theLog.outOrder[2] == 0 && theLog.outOrder[3] == 1);

    record(0, [] { g.finish(1); });
    CHECK(line(theLog.size - 1) == "Game over: P2 wins");

    // The log keeps the newest entries when it is full.
    theLog.clear();
    for (int i = 0; i < journal::CAPACITY + 5; i++) {
        theLog.add(g, journal::Life, 0, 0, 1, i);
        theLog.playSeconds += 10;
    }
    CHECK(theLog.size == journal::CAPACITY && theLog.dropped == 5);
    CHECK(theLog.get(0).value == 5 && theLog.get(theLog.size - 1).value == journal::CAPACITY + 4);
}

static void batteryChecks() {
    CHECK(battery::percent(4200) == 100 && battery::percent(4180) == 100);
    CHECK(battery::percent(3840) == 50);
    CHECK(battery::percent(3300) == 0 && battery::percent(3000) == 0);
    CHECK(battery::percent(2000) == -1 && battery::percent(0) == -1);
    CHECK(battery::percent(5000) == -1);
    int last = 0;
    bool rising = true;
    for (int mv = 3300; mv <= 4200; mv += 5) {
        rising = rising && battery::percent(mv) >= last;
        last = battery::percent(mv);
    }
    CHECK(rising);
}

// A cut-down reply in the shape Archidekt really sends.
static const char ARCHIDEKT_SAMPLE[] = R"json({
 "name":"Sample deck","owner":{"username":"someone"},
 "categories":[{"name":"Commander","includedInDeck":true},{"name":"Land","includedInDeck":true},
   {"name":"Maybeboard","includedInDeck":false}],
 "cards":[
  {"quantity":1,"categories":["Commander"],"deletedAt":null,"card":{"oracleCard":{"name":"Atraxa, Praetors' Voice"}}},
  {"quantity":30,"categories":["Land"],"deletedAt":null,"card":{"oracleCard":{"name":"Forest"}}},
  {"quantity":1,"categories":["Maybeboard"],"deletedAt":null,"card":{"oracleCard":{"name":"Not in deck"}}},
  {"quantity":1,"categories":["Land"],"deletedAt":"2026-01-01","card":{"oracleCard":{"name":"Removed"}}}
 ]})json";

static void deckChecks() {
    JsonDocument in, filter, out;
    decks::archidektFilter(filter);
    CHECK(!deserializeJson(in, ARCHIDEKT_SAMPLE, DeserializationOption::Filter(filter)));
    CHECK(in["owner"].isNull());  // unused parts are never kept
    CHECK(decks::fromArchidekt(in.as<JsonObjectConst>(), "https://archidekt.com/decks/1", out) ==
          nullptr);
    CHECK(String(out["name"] | "") == "Sample deck");
    CHECK(out["commanders"].size() == 1);
    CHECK(out["cards"].size() == 2 && (out["count"] | 0) == 31);
    char label[DECK_LABEL_SIZE];
    decks::shortLabel(out.as<JsonObjectConst>(), label, sizeof(label));
    CHECK(String(label) == "Atraxa");

    CHECK(decks::archidektId("https://archidekt.com/decks/123456/my-deck") == 123456);
    CHECK(decks::archidektId("archidekt.com/decks/42") == 42);
    CHECK(decks::archidektId("https://www.moxfield.com/decks/abc") == 0);
    CHECK(decks::archidektId("https://archidekt.com/decks/12abc") == 0);
    CHECK(decks::archidektId("https://evil.example/decks/5") == 0);

    // Unsafe or empty input is cleaned or refused.
    JsonDocument bad, cleaned;
    deserializeJson(bad, R"x({"name":"X\"<b>","url":"javascript:alert(1)","commanders":["a","b","c"],
        "cards":[[1,"Sol Ring"],[0,"None"],[5000,"Many"],[2,""]]})x");
    CHECK(decks::clean(bad.as<JsonObjectConst>(), cleaned) == nullptr);
    CHECK(String(cleaned["url"] | "?") == "");
    CHECK(cleaned["commanders"].size() == 2);
    CHECK(cleaned["cards"].size() == 1 && (cleaned["count"] | 0) == 1);
    decks::shortLabel(cleaned.as<JsonObjectConst>(), label, sizeof(label));
    CHECK(String(label) == "a");
    deserializeJson(bad, R"({"cards":[]})");
    CHECK(decks::clean(bad.as<JsonObjectConst>(), cleaned) != nullptr);
}

// data/tokens.tsv, built into the firmware.
extern const char TOKENS_TSV[] asm("_binary_data_tokens_tsv_start");
extern const char TOKENS_TSV_END[] asm("_binary_data_tokens_tsv_end");

static void tokenChecks() {
    static tokens::Catalog all;
    CHECK(all.load(TOKENS_TSV, TOKENS_TSV_END - TOKENS_TSV - 1));
    CHECK(all.total() > 800);
    // Every token is in exactly one kind and colour group.
    int sum = 0;
    for (int k = 0; k < tokens::KIND_COUNT; k++) {
        for (int h = 0; h < tokens::HUE_COUNT; h++) sum += all.count(k, h);
    }
    CHECK(sum == all.total());
    CHECK(all.countKind(tokens::Creature) > 500);
    // Each group is alphabetical and holds only what it says.
    bool sorted = true, grouped = true;
    for (int k = 0; k < tokens::KIND_COUNT; k++) {
        for (int h = 0; h < tokens::HUE_COUNT; h++) {
            for (int i = 0; i < all.count(k, h); i++) {
                const tokens::Entry& e = all.at(k, h, i);
                if (tokens::Catalog::hueOf(e) != h) grouped = false;
                if (i > 0 && strcasecmp(all.at(k, h, i - 1).name, e.name) > 0) sorted = false;
            }
        }
    }
    CHECK(sorted);
    CHECK(grouped);
    // Creatures are one run of the list, and a name's variants sit together.
    const int first = all.kindFirst(tokens::Creature);
    const int last = first + all.countKind(tokens::Creature);
    bool run = first == 0 && last <= all.total();
    for (int i = first; i < last; i++) run = run && all.kindOf(i) == tokens::Creature;
    CHECK(run);
    bool together = true;
    for (int i = first; i < last; i++) {
        for (int k = i + 2; k < last && k < i + 40; k++) {
            if (!strcmp(all.entry(i).name, all.entry(k).name) &&
                strcmp(all.entry(i).name, all.entry(i + 1).name) != 0) {
                together = false;
            }
        }
    }
    CHECK(together);
    // A known token: Treasure is a colourless artifact that sacrifices for mana.
    bool treasure = false;
    for (int i = 0; i < all.count(tokens::Artifact, tokens::Colorless); i++) {
        const tokens::Entry& e = all.at(tokens::Artifact, tokens::Colorless, i);
        if (!strcmp(e.name, "Treasure") && strstr(e.text, "Add one mana of any color")) treasure = true;
    }
    CHECK(treasure);
    // Line breaks in rules text come out as real ones, and nothing is cut off mid-name.
    bool breaks = false, names = true;
    for (int i = 0; i < all.total(); i++) {
        if (strchr(all.entry(i).text, '\n')) breaks = true;
        if (!all.entry(i).name[0]) names = false;
    }
    CHECK(breaks);
    CHECK(names);
    // The printable card is the width of the paper, and draws without running out of memory.
    static LGFX_Sprite card;
    CHECK(tokencard::render(card, all.at(tokens::Creature, tokens::Green, 0)));
    CHECK(card.width() == 384 && card.height() == 536);
    card.deleteSprite();
}

void setup() {
    Serial.begin(115200);
    commanderChecks();
    otherModeChecks();
    soloChecks();
    savedDataChecks();
    extraChecks();
    protocolChecks();
    settingsChecks();
    tapChecks();
    turnChecks();
    journalChecks();
    batteryChecks();
    deckChecks();
    tokenChecks();
}

void loop() {
    Serial.printf("%s: %d checks\n%s", failures.length() ? "FAIL" : "PASS", checks,
                  failures.c_str());
    delay(1000);
}
