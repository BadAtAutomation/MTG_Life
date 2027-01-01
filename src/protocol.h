#pragma once
// What linked boards say to each other, and what the screens need to know about
// the link. No hardware dependencies.
//
// One board is the host and owns the game. The others send it commands and show
// the state it sends back, so there is only ever one real copy of the game.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "game.h"

namespace ui {

// A change requested by a screen, a phone or a joined board. Amounts are
// relative, so changes made at the same time add up instead of overwriting.
struct Command {
    enum Type {
        Life, Poison, Cast, Damage, Partner, Reset, NewGame, PickFirst,
        NextTurn, PreviousTurn, SetTurn, EndGame,  // EndGame: value = winning seat or -1
        Energy, Experience,
        Monarch, Initiative,  // value 1: `player` takes it; 0: nobody has it
        DayNight,             // value 0 = neither, 1 = day, 2 = night
        Undo,                 // takes back the latest change
        TYPE_COUNT
    };
    Type type;
    int player;
    int from;   // attacking player, for Damage; solo opponents, for NewGame
    int slot;   // which commander, for Cast and Damage; format, for NewGame
    int value;  // amount; on/off for Partner; players (1 = solo) for NewGame
    uint32_t gameId;  // the game the sender was looking at
};

// Everything the host shares with joined boards.
struct Shared {
    uint32_t gameId;
    bool inGame;
    int pickCount;  // first-player draws so far
    int picked;     // winner of the latest draw, or -1
    game::Game game;
};

constexpr int MAX_LINKED = 5;  // boards that can join a host
constexpr int MAX_FOUND = 4;   // hosts listed while searching

struct LinkStatus {
    enum Role { Off, Host, Searching, Client };
    Role role = Off;
    bool available = false;  // Bluetooth started
    bool connected = false;  // Client: receiving the host's game
    int boards = 0;          // Host: boards joined right now
    uint16_t myId = 0;
    uint16_t hostId = 0;     // Client: the table joined
    uint16_t found[MAX_FOUND] = {};
    int foundCount = 0;
    const char* notice = "";  // why the last attempt failed
    bool wifi = false;        // the home Wi-Fi is up
    char wifiName[33] = "";
    char gateway[28] = "";    // the gateway this Wi-Fi login came from, while on that network
    bool viaWifi = false;     // Client: the table link runs over Wi-Fi
    int wifiBoards = 0;       // Host: boards that joined over Wi-Fi
    bool shareAsking = false; // Host: a joined board asks for the Wi-Fi login; waiting for a yes
    uint16_t shareBoard = 0;  // ...which board
    uint8_t gatewayKey = 0;   // 0 = none typed in, 1 = set, 2 = a gateway refused it
};

class LinkControls {
public:
    virtual ~LinkControls() = default;
    virtual const LinkStatus& status() const = 0;
    virtual void host() = 0;
    virtual void search() = 0;
    virtual void join(uint16_t hostId) = 0;
    virtual void leave() = 0;  // stop hosting, searching or being joined
    // Client: passes a command to the host. False if it couldn't be sent.
    virtual bool send(const Command& c) = 0;
    // The key shown on a gateway's setup page; empty clears it. False if it isn't a key.
    virtual bool setGatewayKey(const char* typed) = 0;
    // Host: the answer to a joined board asking for the Wi-Fi login.
    virtual void answerShare(bool yes) = 0;
};

}  // namespace ui

// ---------------------------------------------------------------- wire format
namespace wire {

constexpr uint8_t VERSION = 3;
// WIFI_ASK (a board with no Wi-Fi to the host) carries its throwaway public key; WIFI_LOGIN
// (the host's answer) carries the host's public key and the login sealed with what they share.
// GATEWAY (a host on its gateway's network to joined boards) names the gateway and network:
// the network name's length, the network name, then the gateway's name. Nothing secret.
enum Message : uint8_t { HELLO = 1, COMMAND = 2, STATE = 3, DENIED = 4, WIFI_ASK = 5, WIFI_LOGIN = 6,
                         GATEWAY = 7 };
constexpr size_t WIFI_ASK_SIZE = 1 + 65;

constexpr size_t HELLO_SIZE = 4;
constexpr size_t COMMAND_SIZE = 11;
constexpr size_t COUNTERS_SIZE = 8 + game::MAX_PLAYERS * game::MAX_COMMANDERS;
constexpr size_t PLAYER_SIZE = COUNTERS_SIZE + 2 + game::DECK_LABEL_SIZE;
constexpr size_t STATE_HEADER = 22;
constexpr size_t STATE_SIZE = STATE_HEADER + game::MAX_PLAYERS * PLAYER_SIZE;

inline void put16(uint8_t* p, uint16_t v) {
    p[0] = v & 0xFF;
    p[1] = v >> 8;
}
inline uint16_t get16(const uint8_t* p) { return p[0] | (p[1] << 8); }
inline void put32(uint8_t* p, uint32_t v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}
inline uint32_t get32(const uint8_t* p) {
    return get16(p) | (static_cast<uint32_t>(get16(p + 2)) << 16);
}
inline int getSigned8(uint8_t v) { return static_cast<int8_t>(v); }

inline size_t encodeHello(uint8_t* out, uint16_t boardId) {
    out[0] = HELLO;
    out[1] = VERSION;
    put16(out + 2, boardId);
    return HELLO_SIZE;
}

inline size_t encodeCommand(uint8_t* out, const ui::Command& c) {
    out[0] = COMMAND;
    out[1] = VERSION;
    out[2] = static_cast<uint8_t>(c.type);
    out[3] = static_cast<uint8_t>(c.player);
    out[4] = static_cast<uint8_t>(c.from);
    out[5] = static_cast<uint8_t>(c.slot);
    out[6] = static_cast<uint8_t>(c.value);
    put32(out + 7, c.gameId);
    return COMMAND_SIZE;
}

// The host still checks that the command makes sense for the game.
inline bool decodeCommand(const uint8_t* in, size_t size, ui::Command& c) {
    if (size != COMMAND_SIZE || in[0] != COMMAND || in[1] != VERSION) return false;
    if (in[2] >= ui::Command::TYPE_COUNT) return false;
    c.type = static_cast<ui::Command::Type>(in[2]);
    c.player = getSigned8(in[3]);
    c.from = getSigned8(in[4]);
    c.slot = getSigned8(in[5]);
    c.value = getSigned8(in[6]);
    c.gameId = get32(in + 7);
    return true;
}

// Small enough to fit in one Bluetooth packet.
inline size_t encodeState(uint8_t* out, const ui::Shared& s) {
    out[0] = STATE;
    out[1] = VERSION;
    put32(out + 2, s.gameId);
    out[6] = s.inGame ? 1 : 0;
    put16(out + 7, static_cast<uint16_t>(s.pickCount));
    out[9] = static_cast<uint8_t>(s.picked);
    out[10] = static_cast<uint8_t>(s.game.format);
    out[11] = static_cast<uint8_t>(s.game.count);
    out[12] = static_cast<uint8_t>(s.game.opponents);
    out[13] = static_cast<uint8_t>(s.game.finished);
    out[14] = static_cast<uint8_t>(s.game.turn);
    out[15] = static_cast<uint8_t>(s.game.firstTurn);
    put16(out + 16, static_cast<uint16_t>(s.game.round));
    put16(out + 18, static_cast<uint16_t>(s.game.turnsPassed));
    out[20] = static_cast<uint8_t>(s.game.winner);
    // Monarch and initiative as seat + 1 (0 = nobody), then day or night.
    out[21] = static_cast<uint8_t>((s.game.monarch + 1) | ((s.game.initiative + 1) << 3) |
                                   (s.game.dayNight << 6));
    uint8_t* p = out + STATE_HEADER;
    for (const game::Player& pl : s.game.players) {
        put16(p, static_cast<uint16_t>(pl.life));
        p[2] = pl.poison;
        p[3] = pl.partner;
        p[4] = pl.casts[0];
        p[5] = pl.casts[1];
        for (int from = 0; from < game::MAX_PLAYERS; from++) {
            for (int slot = 0; slot < game::MAX_COMMANDERS; slot++) {
                p[6 + from * game::MAX_COMMANDERS + slot] = pl.commanderDamage[from][slot];
            }
        }
        p[COUNTERS_SIZE - 2] = pl.energy;
        p[COUNTERS_SIZE - 1] = pl.experience;
        put16(p + COUNTERS_SIZE, static_cast<uint16_t>(pl.deckId));
        memcpy(p + COUNTERS_SIZE + 2, pl.deck, game::DECK_LABEL_SIZE);
        p += PLAYER_SIZE;
    }
    return STATE_SIZE;
}

inline bool decodeState(const uint8_t* in, size_t size, ui::Shared& s) {
    if (size != STATE_SIZE || in[0] != STATE || in[1] != VERSION) return false;
    s.gameId = get32(in + 2);
    s.inGame = in[6] != 0;
    s.pickCount = get16(in + 7);
    s.picked = getSigned8(in[9]);
    s.game.format = in[10];
    s.game.count = in[11];
    s.game.opponents = in[12];
    s.game.finished = in[13];
    s.game.turn = getSigned8(in[14]);
    s.game.firstTurn = getSigned8(in[15]);
    s.game.round = get16(in + 16);
    s.game.turnsPassed = get16(in + 18);
    s.game.winner = getSigned8(in[20]);
    s.game.monarch = (in[21] & 7) - 1;
    s.game.initiative = ((in[21] >> 3) & 7) - 1;
    s.game.dayNight = in[21] >> 6;
    const uint8_t* p = in + STATE_HEADER;
    for (game::Player& pl : s.game.players) {
        pl.life = static_cast<int16_t>(get16(p));
        pl.poison = p[2];
        pl.partner = p[3];
        pl.casts[0] = p[4];
        pl.casts[1] = p[5];
        for (int from = 0; from < game::MAX_PLAYERS; from++) {
            for (int slot = 0; slot < game::MAX_COMMANDERS; slot++) {
                pl.commanderDamage[from][slot] = p[6 + from * game::MAX_COMMANDERS + slot];
            }
        }
        pl.energy = p[COUNTERS_SIZE - 2];
        pl.experience = p[COUNTERS_SIZE - 1];
        pl.deckId = get16(p + COUNTERS_SIZE);
        memcpy(pl.deck, p + COUNTERS_SIZE + 2, game::DECK_LABEL_SIZE);
        p += PLAYER_SIZE;
    }
    s.game.sanitize();
    if (s.picked >= s.game.count) s.picked = -1;
    return true;
}

}  // namespace wire
