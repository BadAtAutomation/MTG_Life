#pragma once
// Screens, drawing and tap handling for the life tracker.
#include <LovyanGFX.hpp>
#include <time.h>

#include "game.h"
#include "journal.h"
#include "homenet.h"
#include "updater.h"
#include "protocol.h"
#include "records.h"
#include "settings.h"
#include "tokens.h"

namespace ui {

constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;

// Draws into `frame`, a SCREEN_W x SCREEN_H canvas. The caller shows it.
class Tracker {
public:
    struct Rect {
        int x, y, w, h;
        bool contains(int px, int py) const {
            return px >= x && px < x + w && py >= y && py < y + h;
        }
    };

    explicit Tracker(LGFX_Sprite& frame) : _frame(frame) {}

    // A short touch that ended at (x, y).
    void tap(int x, int y);
    // Called repeatedly while a touch that started at (x, y) is held down.
    // Returns true if the hold did something.
    bool hold(int x, int y);
    // Called while a finger that started at (startX, startY) is now at (x, y).
    // Returns true once it counts as a swipe up from a player's black bar.
    bool swipe(int startX, int startY, int x, int y);
    // For saving and resuming.
    const game::Game& state() const { return _game; }
    bool inGame() const { return _inGame; }
    void resume(const game::Game& saved);
    // A change from a phone or a joined board. Returns false if it is invalid,
    // meant for an earlier game, or couldn't be passed on to the host.
    // `source` says who made the change, for the log.
    bool apply(const Command& c, uint16_t source = journal::FROM_PHONE);
    // Stored games and decks. Optional.
    void setArchive(Archive* archive) { _archive = archive; }
    // The current game's log, kept by the host.
    const journal::Journal& log() const { return _log; }
    void restoreLog(const journal::Journal& saved);
    void countPlayTime(uint32_t seconds);
    // Call when the real time becomes known.
    void clockWasSet();
    // Host only.
    bool assignDeck(int player, int deckId, const char* label, uint16_t source);
    bool setPlayerName(int player, const char* name);
    bool isJoined() const { return joined(); }
    // `percent` is -1 when there is no battery to report.
    bool setBattery(int percent, bool usb) {
        const bool changed = percent != _batteryPercent || usb != _usb;
        _batteryPercent = percent;
        _usb = usb;
        return changed;
    }
    int batteryPercent() const { return _batteryPercent; }
    bool onUsb() const { return _usb; }
    // This board's screen and power settings, edited on the Settings screen.
    const settings::Settings& config() const { return _config; }
    void setConfig(const settings::Settings& c) { _config = c; }
    // Power off: the Power Off buttons (or the idle timer) ask for it, and the
    // caller then puts the board to sleep.
    void requestPowerOff() {
        _screen = Screen::PoweringOff;
        _powerOff = true;
    }
    bool powerOffRequested() const { return _powerOff; }
    // The link between boards. Optional.
    void setLink(LinkControls* link) { _link = link; }
    // Host: what joined boards should be shown.
    Shared shared() const;
    // Client: replaces this board's game with the host's. True if it differed.
    bool adopt(const Shared& s);
    // True while a joined board can't reach its host.
    bool linkLost() const { return joined() && !_link->status().connected; }
    // The host lets new boards join only while this is true.
    bool linkScreenOpen() const { return _screen == Screen::Link; }
    // Which player this board shows, or -1 for the whole table.
    int view() const { return _view; }
    void setView(int player) {
        _view = player >= 0 && player < game::MAX_PLAYERS ? player : -1;
    }
    // Changes whenever a game is started, reset or resumed.
    uint32_t gameId() const { return _gameId; }
    // First-player draws: how many so far, and the latest result (-1 while
    // none has finished).
    int pickCount() const { return _pickCount; }
    int pickResult() const { return _pickStep >= _pickSteps ? _picked : -1; }
    // Wi-Fi details shown on the "connect phones" screen.
    void setNetwork(const String& ssid, const String& password, const String& url);
    // The tokens that can be browsed and printed. Optional.
    void setTokens(const tokens::Catalog* tokens) { _tokens = tokens; }
    // Lets the board join a home Wi-Fi network. Optional.
    void setHomeNetwork(HomeNetwork* net) { _net = net; }
    // Lets the board update its own firmware over Wi-Fi. Optional.
    void setUpdater(Updater* updater) { _upd = updater; }
    // A file sent from a phone is being written: show how far it is.
    void showUpdateProgress(int percent);
    // Advances animations. Returns true if the screen needs redrawing.
    bool tick(uint32_t nowMs);
    // The turn timer. 0: nothing to do; 1: redraw; 2: redraw and light the screen (time is up).
    int clockTick(uint32_t nowMs);
    void draw();

private:
    enum class Screen {
        Setup, Board, Details, Menu, Picking, Phones, Link, Settings, PoweringOff,
        EndGame, Result, Log, Games, DeckPick, Wifi, WifiKeys, Tokens, Update, Dice
    };
    struct Seat {
        Rect area;
        bool flipped;  // faces the top edge of the device
    };

    // One box on the player details screen.
    struct Tile {
        enum Kind { Damage, Poison, Energy, Experience, Monarch, Initiative, Partner, Tax } kind;
        int from;  // attacking player, for Damage
        int slot;  // which commander, for Damage and Tax
    };
    static constexpr int MAX_TILES = game::MAX_DAMAGE_SOURCES + 8;
    struct Grid {
        Tile tiles[MAX_TILES];
        int count, columns, tileW, tileH;
    };

    // The steps for choosing a new game, and one button on those screens.
    enum class SetupStep { Mode, Seats, SoloFormat, SoloCount, Life };
    struct Choice {
        Rect r;
        const char* title;
        const char* note;
        int value;
        uint32_t color;
    };
    static constexpr int MAX_CHOICES = 6;
    int setupChoices(Choice* out) const;
    void choose(int value);
    void setupBack();
    void openSetup();
    void newGame(int format, int seats, int opponents, int life);

    // Every change to the game goes through submit(), which sends it to the
    // host when this board has joined one.
    bool submit(Command c);
    bool execute(const Command& c, uint16_t source);
    bool change(const Command& c);

    void startLog();
    void openEndGame();
    void tapEndGame(int x, int y);
    void tapResult(int x, int y);
    void tapLog(int x, int y);
    void tapGames(int x, int y);
    void tapDeckPick(int x, int y);
    void drawEndGame();
    void drawResult();
    void drawLog();
    void drawGames();
    void drawDeckPick();
    void drawBattery(LovyanGFX& g, int x, int y);
    // A blue Wi-Fi mark while on Wi-Fi, and a green router while linked to a table.
    void drawLinkMarks(int wifiX, int tableX, int y);
    void drawCenter();
    // True when one player is left and the result hasn't been recorded.
    bool awaitingResult() const {
        return _inGame && !_game.finished && _game.lastStanding() >= 0;
    }

    bool joined() const { return _link && _link->status().role == LinkStatus::Client; }

    // One button on the Link screen.
    struct LinkButton {
        Rect r;
        char text[28];
        int action;
        uint32_t color;
    };
    static constexpr int MAX_LINK_BUTTONS = 6;
    int linkButtons(LinkButton* out) const;
    void tapLink(int x, int y);
    void drawLink();
    void leaveSideScreen();  // back from the phones, link or settings screen

    Rect menuItem(int item) const;
    Rect settingRow(int item) const;
    void tapSettings(int x, int y);
    void drawSettings();

    // The player filling the screen, or -1 when the whole table is shown.
    int viewSeat() const {
        return !_game.solo() && _view < _game.count ? _view : -1;
    }
    bool fullScreen() const { return _game.solo() || viewSeat() >= 0; }

    Grid detailGrid() const;
    Rect menuButton() const;  // bounds of the round menu button on the board
    Rect pickButton() const;  // the "pick first" pill beside it
    bool pickVisible() const;
    // The menu along the top of the mode, link, log, games and settings screens.
    bool hasTopBar() const;
    int activeTab() const;
    bool tapTopBar(int x, int y);
    void drawTopBar();
    bool onMenuButton(int x, int y) const;
    Seat seat(int player) const;
    int seatAt(int x, int y) const;
    bool adjustLife(int x, int y, int amount);
    int barAt(int x, int y) const;  // whose black bar is here, or -1

    void tapSetup(int x, int y);
    void tapBoard(int x, int y);
    void tapDetails(int x, int y);
    void tapMenu(int x, int y);
    void startPicking();
    void animatePick(int winner);

    void drawSetup();
    void drawBoard();
    void drawPanel(int player);
    void drawDetails();
    void drawMenu();
    void drawPhones();

    // Tokens: kind, then colour, then a list, then one token.
    enum class TokenStep { Kind, Hue, List, Card, Creature };
    void openTokens();
    void tapTokens(int x, int y);
    void drawTokens();
    int tokenHues(int* out) const;  // colours that have tokens of the chosen kind
    enum class CreatureStep { Letter, Name, Pt, Color, Variants, Card };
    CreatureStep creatureStep(int* cand, int* count) const;
    int creatureCandidates(int* out, int most) const;
    int creatureNames(int unused, int* firsts, int most) const;
    int creaturePowers(const char** out) const;
    void tapCreature(int x, int y);
    void drawCreature();
    void drawTokenCard(int index);
    bool backCreature();
    void leaveTokens();

    // Home Wi-Fi setup: status, a list of networks, and a keyboard.
    struct Key {
        Rect r;
        char label[6];
        int code;  // a character, or one of the KEY_ values
    };
    static constexpr int MAX_KEYS = 34;
    int keyboardKeys(Key* out) const;
    void openUpdate();
    void tapUpdate(int x, int y);
    void drawUpdate();
    void tapWifi(int x, int y);
    void tapWifiKeys(int x, int y);
    void drawWifi();
    void drawWifiKeys();
    void openDice();
    void tapDice(int x, int y);
    void drawDice();
    bool sharePending() const;
    void drawSharePrompt();
    void drawBadges(LGFX_Sprite& panel, int player, int w, bool flipped, int areaX);
    bool turnOverTime() const;
    uint32_t turnSeconds() const;
    void rememberForUndo(const game::Game& was, const Command& c);
    bool undoLast();
    void openKeyboard(const String& title, bool isName);
    void finishKeyboard();
    void button(LovyanGFX& g, const Rect& r, const char* label, uint32_t color);

    LGFX_Sprite& _frame;
    game::Game _game;
    Screen _screen = Screen::Setup;
    SetupStep _step = SetupStep::Mode;
    int _setupFormat = game::Commander;
    int _setupSeats = 4;      // 1 = solo
    int _setupOpponents = 0;
    bool _inGame = false;
    int _selected = 0;     // player shown on the details screen
    int _confirming = -1;  // menu button waiting for a second tap
    int _settingsPage = 0;
    bool _confirmPartnerOff = false;

    // Turn timer: when the current turn began, and what turn that was.
    uint32_t _turnStartMs = 0;
    int _timerTurn = -2, _timerPassed = -1;
    uint32_t _timerGame = 0;
    uint32_t _timerShownSec = 0;
    bool _timerWasOver = false;
    bool _timerPaused = false;
    uint32_t _timerPausedAtMs = 0;
    uint32_t timerNow() const;
    bool timerShown() const;
    void toggleTimerPause();
    Rect timerPill(char* text, size_t size);

    // The host keeps the game as it was before recent changes, for Undo. A run of taps on the
    // same counter counts as one change.
    static constexpr int UNDO_DEPTH = 12;
    game::Game _undo[UNDO_DEPTH];
    int _undoCount = 0;
    Command _undoKey{};
    uint32_t _undoAtMs = 0;
    // The running change to each player's life from recent taps, shown ghosted.
    int _lifeDelta[game::MAX_PLAYERS] = {};
    uint32_t _lifeAt[game::MAX_PLAYERS] = {};
    void noteLifeChange(const game::Game& was);

    // Dice screen: what was rolled last.
    char _diceText[28] = "";
    char _diceNote[20] = "";
    int _diceRolls = 0;

    int _picked = -1;      // winner of the first-player draw
    int _highlight = -1;
    int _pickStep = 0;
    int _pickSteps = 0;
    uint32_t _nextStepMs = 0;
    int _pickCount = 0;
    uint32_t _gameId = 1;

    String _ssid, _password, _url;

    const tokens::Catalog* _tokens = nullptr;
    TokenStep _tokenStep = TokenStep::Kind;
    int _tokenKind = 0, _tokenHue = 0;
    int _tokenTop = 0;     // list: first row shown
    int _tokenCard = -1;   // the token being shown, by its place in the whole list
    int _tokenScroll = 0;  // its text, lines scrolled
    // Creatures are found by first letter, name, power/toughness, then colour. Each
    // choice is kept, and a step with only one possible answer is skipped.
    int _cLetter = -1, _cName = -1, _cHue = -1;
    char _cPt[10] = "";
    const char* _tokenNote = nullptr;

    HomeNetwork* _net = nullptr;
    uint32_t _netSeen = 0;
    Updater* _upd = nullptr;
    uint32_t _updSeen = 0;
    int _webUpdatePercent = -1;  // a file from a phone is arriving
    bool _showList = false;       // Wi-Fi screen: list of networks, not the status
    bool _confirmForget = false;
    // Phones screen: show the hotspot's codes although home Wi-Fi is there to use.
    bool _phonesHotspot = false;
    bool _typingName = false;     // keyboard: the network name, not its password
    String _typed, _chosen, _keyTitle;       // text so far; the network being set up
    int _keyPage = 0;             // 0 abc, 1 ABC, 2 numbers, 3 symbols
    const char* _keyError = nullptr;

    LinkControls* _link = nullptr;
    settings::Settings _config;
    Archive* _archive = nullptr;
    journal::Journal _log{};
    int _page = 0;  // on the log, past games and deck screens
    bool _clockSet = false;
    int _batteryPercent = -1;
    bool _usb = false;
    bool _powerOff = false;
    int _view = -1;
};

}  // namespace ui
