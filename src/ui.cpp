#include "ui.h"

#include <Arduino.h>
#include <esp_random.h>

#include "ui_style.h"

namespace ui {
namespace {

constexpr int STRIP_H = 34;  // black bar along each player's near edge
constexpr int SWIPE_PX = 28;  // upward travel that opens player details
constexpr uint32_t LIFE_GHOST_MS = 2500;  // how long the ghosted change stays up
constexpr int BAR_H = 26;   // the menu along the top of some screens
constexpr int MENU_R = 19;   // menu button in the middle of the board
constexpr int HOLD_STEP = 10;

constexpr int HEADER_H = 42;
const Tracker::Rect TURN_BUTTON{126, 4, 58, 31};
const Tracker::Rect DECK_BUTTON{187, 4, 58, 31};
const Tracker::Rect DONE_BUTTON{248, 4, 69, 31};
const Tracker::Rect WIFI_BUTTON{176, 188, 138, 36};  // on the phones screen
// ...and the two ways a phone can connect, one of which is picked.
const Tracker::Rect SAME_WIFI_BUTTON{176, 36, 138, 28}, BOARD_WIFI_BUTTON{176, 68, 138, 28};

// Screen <-> player coordinates for something rotated to face the top edge.
void flipPoint(int w, int h, int& x, int& y) {
    x = w - 1 - x;
    y = h - 1 - y;
}

}  // namespace

// Players are numbered clockwise: top row left to right, then bottom row right
// to left. A solo game uses the whole screen.
Tracker::Seat Tracker::seat(int player) const {
    if (fullScreen()) return {{0, 0, SCREEN_W, SCREEN_H}, false};
    const int top = (_game.count + 1) / 2;
    const int bottom = _game.count - top;
    const bool onTop = player < top;
    const int columns = onTop ? top : bottom;
    const int column = onTop ? player : bottom - 1 - (player - top);
    const int x0 = SCREEN_W * column / columns;
    const int x1 = SCREEN_W * (column + 1) / columns;
    return {{x0, onTop ? 0 : SCREEN_H / 2, x1 - x0, SCREEN_H / 2}, onTop};
}

int Tracker::seatAt(int x, int y) const {
    if (viewSeat() >= 0) return viewSeat();
    for (int i = 0; i < _game.count; i++) {
        if (seat(i).area.contains(x, y)) return i;
    }
    return -1;
}

// In the middle of the table, or out of the way in the corner when solo.
Tracker::Rect Tracker::menuButton() const {
    const int cx = fullScreen() ? SCREEN_W - 26 : SCREEN_W / 2;
    const int cy = fullScreen() ? 26 : SCREEN_H / 2;
    return {cx - MENU_R, cy - MENU_R, MENU_R * 2 + 1, MENU_R * 2 + 1};
}

bool Tracker::onMenuButton(int x, int y) const {
    const Rect r = menuButton();
    if (awaitingResult() && Rect{r.x - 45, r.y, r.w + 90, r.h}.contains(x, y)) return true;
    const int dx = x - (r.x + MENU_R), dy = y - (r.y + MENU_R);
    return dx * dx + dy * dy <= (MENU_R + 3) * (MENU_R + 3);
}

// -amount on the player's left half, +amount on their right half.
bool Tracker::adjustLife(int x, int y, int amount) {
    if (onMenuButton(x, y)) return false;
    const int i = seatAt(x, y);
    if (i < 0) return false;
    const Seat s = seat(i);
    int lx = x - s.area.x, ly = y - s.area.y;
    if (s.flipped) flipPoint(s.area.w, s.area.h, lx, ly);
    if (ly >= s.area.h - STRIP_H) return false;
    return submit({Command::Life, i, 0, 0, lx < s.area.w / 2 ? -amount : amount, 0});
}

// A board that joined this table has no Wi-Fi and asks for ours: yes or no, over any screen.
static const Tracker::Rect SHARE_YES{40, 132, 110, 40}, SHARE_NO{170, 132, 110, 40};

bool Tracker::sharePending() const {
    return _link && _link->status().shareAsking && _screen != Screen::PoweringOff;
}

void Tracker::drawSharePrompt() {
    _frame.fillRoundRect(16, 44, 288, 138, 12, BLACK);
    _frame.drawRoundRect(16, 44, 288, 138, 12, WHITE);
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString("SHARE YOUR WI-FI?", SCREEN_W / 2, 62);
    char board[40];
    snprintf(board, sizeof(board), "Board %04X wants to join", _link->status().shareBoard);
    _frame.setFont(&fonts::FreeSans9pt7b);
    _frame.drawString(board, SCREEN_W / 2, 90);
    String name = _net ? _net->homeName() : String("");
    while (name.length() > 3 && _frame.textWidth(name) > 250) name.remove(name.length() - 1);
    _frame.setTextColor(YELLOW);
    _frame.drawString(name, SCREEN_W / 2, 112);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, SHARE_YES, "SHARE", 0x1F6B3Au);
    button(_frame, SHARE_NO, "NO", 0x8C2A2Au);
}

void Tracker::tap(int x, int y) {
    if (sharePending()) {  // the question comes first; other taps wait
        if (SHARE_YES.contains(x, y)) _link->answerShare(true);
        else if (SHARE_NO.contains(x, y)) _link->answerShare(false);
        return;
    }
    if (hasTopBar() && y < BAR_H && tapTopBar(x, y)) return;
    switch (_screen) {
        case Screen::Setup: tapSetup(x, y); break;
        case Screen::Board: tapBoard(x, y); break;
        case Screen::Details: tapDetails(x, y); break;
        case Screen::Menu: tapMenu(x, y); break;
        case Screen::Phones:
            if (_net && !_config.lowPower() && WIFI_BUTTON.contains(x, y)) {
                _showList = false;
                _confirmForget = false;
                _netSeen = _net->revision();
                _screen = Screen::Wifi;
            } else if (!_config.lowPower() && _ssid.length() &&
                       (SAME_WIFI_BUTTON.contains(x, y) || BOARD_WIFI_BUTTON.contains(x, y))) {
                // The home Wi-Fi button does nothing until there is home Wi-Fi.
                _phonesHotspot = BOARD_WIFI_BUTTON.contains(x, y);
            } else {
                leaveSideScreen();
            }
            break;
        case Screen::Tokens: tapTokens(x, y); break;
        case Screen::Update: tapUpdate(x, y); break;
        case Screen::Dice: tapDice(x, y); break;
        case Screen::Wifi: tapWifi(x, y); break;
        case Screen::WifiKeys: tapWifiKeys(x, y); break;
        case Screen::Link: tapLink(x, y); break;
        case Screen::Settings: tapSettings(x, y); break;
        case Screen::PoweringOff: break;
        case Screen::EndGame: tapEndGame(x, y); break;
        case Screen::Result: tapResult(x, y); break;
        case Screen::Log: tapLog(x, y); break;
        case Screen::Games: tapGames(x, y); break;
        case Screen::DeckPick: tapDeckPick(x, y); break;
        case Screen::Picking:
            // Ignored until the draw has finished.
            if (_pickStep >= _pickSteps) _screen = Screen::Board;
            break;
    }
}

bool Tracker::hold(int x, int y) {
    return _screen == Screen::Board && adjustLife(x, y, HOLD_STEP);
}

bool Tracker::swipe(int startX, int startY, int x, int y) {
    if (_screen != Screen::Board || onMenuButton(startX, startY)) return false;
    const int i = seatAt(startX, startY);
    if (i < 0) return false;
    const Seat s = seat(i);
    int sx = startX - s.area.x, sy = startY - s.area.y;
    int lx = x - s.area.x, ly = y - s.area.y;
    if (s.flipped) {
        flipPoint(s.area.w, s.area.h, sx, sy);
        flipPoint(s.area.w, s.area.h, lx, ly);
    }
    // "Up" is toward the middle of the table from this player's side.
    const int up = sy - ly;
    if (sy < s.area.h - STRIP_H || up < SWIPE_PX || up <= abs(lx - sx)) return false;
    _selected = i;
    _confirmPartnerOff = false;
    _screen = Screen::Details;
    return true;
}

void Tracker::resume(const game::Game& saved) {
    _game = saved;
    _inGame = true;
    _gameId = esp_random();
    _screen = _game.finished ? Screen::Result : Screen::Board;
}

void Tracker::setNetwork(const String& ssid, const String& password, const String& url) {
    _ssid = ssid;
    _password = password;
    _url = url;
}

void Tracker::newGame(int format, int seats, int opponents, int life) {
    if (!_game.start(format, seats, opponents, life)) return;
    _inGame = true;
    _gameId = esp_random();
    _picked = -1;
    // A new game may seat different people. A rematch keeps their names.
    memset(_log.names, 0, sizeof(_log.names));
    startLog();
}

bool Tracker::apply(const Command& c, uint16_t source) {
    if (c.gameId != _gameId) return false;
    return joined() ? _link->send(c) : execute(c, source);
}

bool Tracker::submit(Command c) {
    c.gameId = _gameId;
    return apply(c, journal::FROM_BOARD);
}

// Makes a change and writes down what it did.
bool Tracker::execute(const Command& c, uint16_t source) {
    if (c.type == Command::NewGame) {
        _undoCount = 0;
        if (!game::validSetup(c.slot, c.value, c.from) || c.player < 0) return false;
        // The starting life travels in steps of 5; 0 means the usual.
        if (c.player * 5 > game::MAX_START_LIFE) return false;
        newGame(c.slot, c.value, c.from, c.player * 5);
        // Leave the join screens up while other people are still connecting.
        if (_screen != Screen::Phones && _screen != Screen::Link) _screen = Screen::Board;
        return true;
    }
    if (!_inGame) return false;
    if (c.type == Command::Reset) {
        // A reset keeps decks but starts a fresh game and log.
        _game.reset();
        memset(_lifeAt, 0, sizeof(_lifeAt));
        _undoCount = 0;
        _gameId = esp_random();
        _picked = -1;
        startLog();
        if (_screen == Screen::Details || _screen == Screen::Picking ||
            _screen == Screen::Result || _screen == Screen::EndGame) {
            _screen = Screen::Board;
        }
        return true;
    }
    if (_game.finished) return false;  // the result is already recorded
    const game::Game was = _game;
    if (c.type == Command::Undo) {
        if (!undoLast()) return false;
    } else {
        if (!change(c)) return false;
        rememberForUndo(was, c);
    }
    _log.observe(was, _game, source);
    noteLifeChange(was);
    if (_game.finished) {
        if (_archive) _archive->record(_game, _log);
        if (_screen != Screen::Phones && _screen != Screen::Link) _screen = Screen::Result;
    }
    return true;
}

// Keeps the game as it was before `c`, unless `c` carries straight on from the last change.
void Tracker::rememberForUndo(const game::Game& was, const Command& c) {
    if (c.type == Command::PickFirst || c.type == Command::EndGame) return;
    const uint32_t now = millis();
    const bool same = _undoCount && c.type == _undoKey.type && c.player == _undoKey.player &&
                      c.from == _undoKey.from && c.slot == _undoKey.slot &&
                      now - _undoAtMs < 3000;
    _undoAtMs = now;
    _undoKey = c;
    if (same) return;
    if (_undoCount == UNDO_DEPTH) {
        for (int i = 1; i < UNDO_DEPTH; i++) _undo[i - 1] = _undo[i];
        _undoCount--;
    }
    _undo[_undoCount++] = was;
}

// Goes back to how the game was before the latest change. With nothing kept (for example
// after a restart) it can still take back a passed turn.
bool Tracker::undoLast() {
    _undoKey = Command{};
    if (!_undoCount) return _game.previousTurn();
    game::Game back = _undo[--_undoCount];
    // Decks are chosen outside the game's own changes, so undoing never touches them.
    for (int i = 0; i < game::MAX_PLAYERS; i++) {
        back.players[i].deckId = _game.players[i].deckId;
        memcpy(back.players[i].deck, _game.players[i].deck, game::DECK_LABEL_SIZE);
    }
    _game = back;
    return true;
}

bool Tracker::change(const Command& c) {
    const bool playerOk = c.player >= 0 && c.player < _game.count;
    const int step = game::clampInt(c.value, -1, 1);
    switch (c.type) {
        case Command::PickFirst:
            if (_game.solo()) return false;
            startPicking();
            _game.setFirst(_picked);  // ignored once turns are being passed
            return true;
        case Command::NextTurn: return _game.nextTurn();
        case Command::PreviousTurn: return _game.previousTurn();
        case Command::SetTurn:
            if (!playerOk) return false;
            if (!_game.setFirst(c.player)) _game.setTurn(c.player);
            return true;
        case Command::EndGame: return _game.finish(c.value);
        case Command::Life:
            if (!playerOk) return false;
            _game.changeLife(c.player, game::clampInt(c.value, -10, 10));
            return true;
        case Command::Poison:
            if (!playerOk) return false;
            _game.changePoison(c.player, step);
            return true;
        case Command::Energy:
            if (!playerOk) return false;
            _game.changeEnergy(c.player, step);
            return true;
        case Command::Experience:
            if (!playerOk) return false;
            _game.changeExperience(c.player, step);
            return true;
        case Command::Monarch:
        case Command::Initiative: {
            if (!playerOk) return false;
            const bool monarch = c.type == Command::Monarch;
            const int holder = monarch ? _game.monarch : _game.initiative;
            if (c.value != 0) {
                if (monarch) _game.setMonarch(c.player);
                else _game.setInitiative(c.player);
            } else if (holder == c.player) {  // only the holder can give it up
                if (monarch) _game.setMonarch(-1);
                else _game.setInitiative(-1);
            } else {
                return false;
            }
            return true;
        }
        case Command::DayNight:
            if (c.value < 0 || c.value > 2) return false;
            _game.dayNight = c.value;
            return true;
        case Command::Cast:
            if (!playerOk || c.slot < 0 || c.slot >= _game.taxCount(c.player)) return false;
            _game.changeCasts(c.player, c.slot, step);
            return true;
        case Command::Damage: {
            if (!playerOk) return false;
            game::DamageSource sources[game::MAX_DAMAGE_SOURCES];
            const int n = _game.damageSources(c.player, sources);
            for (int i = 0; i < n; i++) {
                if (sources[i].from == c.from && sources[i].slot == c.slot) {
                    _game.changeCommanderDamage(c.player, c.from, c.slot, step);
                    return true;
                }
            }
            return false;
        }
        case Command::Partner:
            if (!playerOk || !_game.rules().partner) return false;
            _game.setPartner(c.player, c.value != 0);
            _confirmPartnerOff = false;  // the tiles on screen may have moved
            return true;
        default: return false;
    }
}

Shared Tracker::shared() const { return {_gameId, _inGame, _pickCount, _picked, _game}; }

bool Tracker::adopt(const Shared& s) {
    const bool isNewGame = s.gameId != _gameId;
    const bool newDraw = !isNewGame && s.pickCount != _pickCount;
    const bool justFinished = s.game.finished && (isNewGame || !_game.finished);
    const bool started = s.inGame && !_inGame;
    const bool same = !isNewGame && !newDraw && s.inGame == _inGame &&
                      memcmp(&s.game, &_game, sizeof(_game)) == 0;
    if (same) return false;

    const game::Game before = _game;
    _gameId = s.gameId;
    _inGame = s.inGame;
    _game = s.game;
    if (isNewGame) memset(_lifeAt, 0, sizeof(_lifeAt));
    else noteLifeChange(before);
    _pickCount = s.pickCount;
    if (isNewGame) {
        _picked = -1;
        _pickStep = _pickSteps = 0;
        _confirmPartnerOff = false;
    }
    const bool playing = _screen == Screen::Board || _screen == Screen::Details ||
                         _screen == Screen::Picking;
    if (!_inGame && playing) {
        // The host is choosing the next game; offer the same choice here.
        _step = SetupStep::Mode;
        _screen = Screen::Setup;
    } else if (_inGame && _screen == Screen::Setup && (isNewGame || started)) {
        _screen = Screen::Board;
    } else if (isNewGame && (_screen == Screen::Details || _screen == Screen::Picking)) {
        _screen = Screen::Board;
    } else if (_screen == Screen::Details && _selected >= _game.count) {
        _screen = Screen::Board;
    }
    if (justFinished && _inGame &&
        (_screen == Screen::Board || _screen == Screen::Details || _screen == Screen::EndGame)) {
        _screen = Screen::Result;
    } else if (!_game.finished && (_screen == Screen::Result || _screen == Screen::EndGame) &&
               isNewGame) {
        _screen = Screen::Board;
    }
    if (newDraw && s.picked >= 0 && _inGame) animatePick(s.picked);
    return true;
}

// Seconds into the current turn.
// The clock the turn timer reads: frozen while the timer is paused.
uint32_t Tracker::timerNow() const { return _timerPaused ? _timerPausedAtMs : millis(); }

uint32_t Tracker::turnSeconds() const { return (timerNow() - _turnStartMs) / 1000; }

// The game clock keeps running; only the turn timer stops. The host logs both ends.
void Tracker::toggleTimerPause() {
    if (_timerPaused) {
        const uint32_t paused = (millis() - _timerPausedAtMs) / 1000;
        _turnStartMs += millis() - _timerPausedAtMs;
        _timerPaused = false;
        if (!joined()) {
            _log.add(_game, journal::TimerResumed, -1, journal::FROM_BOARD,
                     paused > 32000 ? 32000 : static_cast<int>(paused));
        }
    } else {
        _timerPausedAtMs = millis();
        _timerPaused = true;
        if (!joined()) {
            const uint32_t at = turnSeconds();
            _log.add(_game, journal::TimerPaused, -1, journal::FROM_BOARD, 0,
                     at > 32000 ? 32000 : static_cast<int>(at));
        }
    }
}

bool Tracker::timerShown() const {
    return _config.turnLimitMs() && _inGame && _game.turn >= 0 && !_game.finished;
}

// The turn timer in the middle line, at the right end. Tapping it pauses it.
Tracker::Rect Tracker::timerPill(char* text, size_t size) {
    const uint32_t sec = turnSeconds();
    snprintf(text, size, "%s%u:%02u", _timerPaused ? "II " : "", static_cast<unsigned>(sec / 60),
             static_cast<unsigned>(sec % 60));
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    const int w = _frame.textWidth(text) + 16, h = 30;
    // Solo, the menu button is in the top right corner: stay left of it.
    const int right = fullScreen() ? menuButton().x - 6 : SCREEN_W - 3;
    return {right - w, fullScreen() ? 4 : SCREEN_H / 2 - h / 2, w, h};
}

bool Tracker::turnOverTime() const {
    const uint32_t limit = _config.turnLimitMs();
    return limit && _inGame && _game.turn >= 0 && !_game.finished && _game.turn == _timerTurn &&
           timerNow() - _turnStartMs >= limit;
}

int Tracker::clockTick(uint32_t nowMs) {
    // A new turn (or a new game) starts the clock again.
    if (_game.turn != _timerTurn || _game.turnsPassed != _timerPassed || _gameId != _timerGame) {
        const bool sameGame = _gameId == _timerGame;
        _timerTurn = _game.turn;
        _timerPassed = _game.turnsPassed;
        _timerGame = _gameId;
        _turnStartMs = nowMs;
        _timerWasOver = false;
        // A new turn ends a pause; the log records it like any resume.
        if (_timerPaused && !joined() && sameGame) {
            const uint32_t paused = (nowMs - _timerPausedAtMs) / 1000;
            _log.add(_game, journal::TimerResumed, -1, journal::FROM_BOARD,
                     paused > 32000 ? 32000 : static_cast<int>(paused));
        }
        _timerPaused = false;
    }
    if (_timerPaused) return 0;
    if (!_config.turnLimitMs() || !_inGame || _game.turn < 0 || _game.finished ||
        _screen != Screen::Board) {
        return 0;
    }
    const uint32_t sec = (nowMs - _turnStartMs) / 1000;
    if (sec == _timerShownSec) return 0;
    _timerShownSec = sec;
    const bool over = turnOverTime();
    const bool justOver = over && !_timerWasOver;
    _timerWasOver = over;
    return justOver ? 2 : 1;
}

// Adds up how much each player's life moved, so a run of taps shows one total.
void Tracker::noteLifeChange(const game::Game& was) {
    if (was.count != _game.count) return;
    for (int i = 0; i < _game.count; i++) {
        const int d = _game.players[i].life - was.players[i].life;
        if (!d) continue;
        const uint32_t now = millis();
        if (!_lifeAt[i] || now - _lifeAt[i] > LIFE_GHOST_MS) _lifeDelta[i] = 0;
        _lifeDelta[i] += d;
        _lifeAt[i] = _lifeDelta[i] ? now : 0;
    }
}

bool Tracker::tick(uint32_t nowMs) {
    bool faded = false;
    for (int i = 0; i < game::MAX_PLAYERS; i++) {
        if (_lifeAt[i] && nowMs - _lifeAt[i] > LIFE_GHOST_MS) {
            _lifeAt[i] = 0;
            _lifeDelta[i] = 0;
            faded = true;
        }
    }
    if (faded && _screen == Screen::Board) return true;
    if (_net && (_screen == Screen::Wifi || _screen == Screen::Phones) && _net->revision() != _netSeen) {
        _netSeen = _net->revision();
        return true;
    }
    if (_upd && _screen == Screen::Update && _upd->revision() != _updSeen) {
        _updSeen = _upd->revision();
        return true;
    }
    if (_screen != Screen::Picking || _pickStep >= _pickSteps) return false;
    if (static_cast<int32_t>(nowMs - _nextStepMs) < 0) return false;
    _pickStep++;
    // Count backwards from the winner so the last step lands on them.
    const int behind = (_pickSteps - _pickStep) % _game.count;
    _highlight = (_picked + _game.count - behind) % _game.count;
    _nextStepMs = nowMs + 60 + 240u * _pickStep * _pickStep / (_pickSteps * _pickSteps);
    return true;
}

// ---------------------------------------------------------------- taps

// The button along the bottom of the setup screens: join info or back.
static constexpr int FOOT_X = 70, FOOT_W = 180;
// On the mode screen: phones, linked boards and settings.
static constexpr int THIRD_W = 100;
static constexpr int thirdX(int i) { return 6 + i * (THIRD_W + 4); }

static const char* const NUMBERS[] = {"0", "1", "2", "3", "4", "5", "6"};
static const char* const LIFE_NOTES[game::FORMAT_COUNT] = {"40 life", "20 life", "25 or 30 life",
                                                           "20 life", "30 life, teams"};
static const char* const MODE_TITLES[game::FORMAT_COUNT] = {"COMMANDER", "STANDARD", "BRAWL",
                                                            "OATHBREAKER", "2-HEAD GIANT"};
static constexpr int SOLO_CHOICE = game::FORMAT_COUNT;

// The buttons for the current setup step. Drawing and tapping both use this.
int Tracker::setupChoices(Choice* out) const {
    int n = 0;
    const auto gridCell = [](int i, int top, int height) {
        return Rect{6 + i % 2 * 158, top + i / 2 * (height + 6), 150, height};
    };
    const auto numbers = [&](int first, int last) {
        const int total = last - first + 1;
        const int left = (SCREEN_W - (total * 46 + (total - 1) * 6)) / 2;
        for (int v = first; v <= last; v++) {
            out[n] = {{left + n * 52, 100, 46, 70}, NUMBERS[v], nullptr, v, PLAYER_COLORS[n]};
            n++;
        }
    };
    switch (_step) {
        case SetupStep::Mode:
            for (int f = 0; f < game::FORMAT_COUNT; f++) {
                out[n] = {gridCell(n, 36, 50), MODE_TITLES[f], LIFE_NOTES[f], f, PLAYER_COLORS[f]};
                n++;
            }
            out[n] = {gridCell(n, 36, 50), "SOLO", "just your counters", SOLO_CHOICE,
                      PLAYER_COLORS[5]};
            n++;
            break;
        case SetupStep::Seats:
            numbers(game::MIN_PLAYERS, game::rulesFor(_setupFormat).maxSeats);
            break;
        case SetupStep::SoloFormat:
            for (int f = 0; f < game::FORMAT_COUNT; f++) {
                if (game::rulesFor(f).teams) continue;
                out[n] = {gridCell(n, 56, 62), MODE_TITLES[f], LIFE_NOTES[f], f, PLAYER_COLORS[f]};
                n++;
            }
            break;
        case SetupStep::SoloCount:
            numbers(1, game::maxSoloOpponents(_setupFormat));
            break;
        case SetupStep::Life: {
            static const int LIVES[] = {20, 25, 30, 40, 50, 60};
            static const char* const TEXT[] = {"20", "25", "30", "40", "50", "60"};
            const int usual = game::usualLife(_setupFormat, _setupSeats, _setupOpponents);
            for (int i = 0; i < 6; i++) {
                out[n] = {{6 + i % 3 * 104, 70 + i / 3 * 66, 96, 58}, TEXT[i],
                          LIVES[i] == usual ? "usual" : nullptr, LIVES[i], PLAYER_COLORS[i]};
                n++;
            }
            break;
        }
    }
    return n;
}

void Tracker::openSetup() {
    // A joined board leaves the host's game running until a new one is chosen.
    if (!joined()) _inGame = false;
    _step = SetupStep::Mode;
    _screen = Screen::Setup;
}

void Tracker::choose(int value) {
    int format = _setupFormat, seats = 1, opponents = 0;
    switch (_step) {
        case SetupStep::Mode:
            if (value == SOLO_CHOICE) {
                _step = SetupStep::SoloFormat;
            } else {
                _setupFormat = value;
                _step = SetupStep::Seats;
            }
            return;
        case SetupStep::Seats:
            _setupSeats = value;
            _setupOpponents = 0;
            _step = SetupStep::Life;
            return;
        case SetupStep::SoloFormat:
            _setupFormat = value;
            _setupSeats = 1;
            _setupOpponents = 0;
            _step = game::maxSoloOpponents(value) ? SetupStep::SoloCount : SetupStep::Life;
            return;
        case SetupStep::SoloCount:
            _setupOpponents = value;
            _step = SetupStep::Life;
            return;
        case SetupStep::Life:
            format = _setupFormat;
            seats = _setupSeats;
            opponents = _setupOpponents;
            // Choosing the usual number keeps the format's own rule (25 or 30 in Brawl).
            if (value == game::usualLife(format, seats, opponents)) value = 0;
            break;
    }
    submit({Command::NewGame, value / 5, opponents, format, seats, 0});
    _step = SetupStep::Mode;
    if (_inGame) _screen = Screen::Board;
}

void Tracker::setupBack() {
    switch (_step) {
        case SetupStep::Life:
            if (_setupSeats > 1) _step = SetupStep::Seats;
            else _step = game::maxSoloOpponents(_setupFormat) ? SetupStep::SoloCount : SetupStep::SoloFormat;
            break;
        case SetupStep::SoloCount: _step = SetupStep::SoloFormat; break;
        default: _step = SetupStep::Mode; break;
    }
}

void Tracker::tapSetup(int x, int y) {
    if (_step != SetupStep::Mode && Rect{FOOT_X, FOOT_Y, FOOT_W, FOOT_H}.contains(x, y)) {
        setupBack();
        return;
    }
    Choice choices[MAX_CHOICES];
    const int n = setupChoices(choices);
    for (int i = 0; i < n; i++) {
        if (choices[i].r.contains(x, y)) {
            choose(choices[i].value);
            return;
        }
    }
}

void Tracker::tapBoard(int x, int y) {
    if (pickVisible() && pickButton().contains(x, y)) {
        submit({Command::PickFirst, 0, 0, 0, 0, 0});
        return;
    }
    if (timerShown()) {
        char text[16];
        const Rect r = timerPill(text, sizeof(text));
        if (Rect{r.x - 8, r.y - 8, r.w + 11, r.h + 16}.contains(x, y)) {
            toggleTimerPause();
            return;
        }
    }
    if (onMenuButton(x, y)) {
        _confirming = -1;
        if (awaitingResult()) openEndGame();
        else _screen = Screen::Menu;
        return;
    }
    if (_game.finished) {
        _screen = Screen::Result;
        return;
    }
    if (adjustLife(x, y, 1)) return;
    // A swipe up from the black bar opens details. A tap on it only does
    // something for the player whose turn it is: it ends the turn.
    if (barAt(x, y) >= 0 && barAt(x, y) == _game.turn) {
        submit({Command::NextTurn, 0, 0, 0, 0, 0});
    }
}

int Tracker::barAt(int x, int y) const {
    const int i = seatAt(x, y);
    if (i < 0) return -1;
    const Seat s = seat(i);
    int lx = x - s.area.x, ly = y - s.area.y;
    if (s.flipped) flipPoint(s.area.w, s.area.h, lx, ly);
    return ly >= s.area.h - STRIP_H ? i : -1;
}

// One tile per opposing commander, then poison, the partner switch and the
// player's own taxes, as far as the game mode uses them. The switch comes before
// the tax tiles so it doesn't move when tapped.
Tracker::Grid Tracker::detailGrid() const {
    Grid g{};
    game::DamageSource sources[game::MAX_DAMAGE_SOURCES];
    const int damage = _game.damageSources(_selected, sources);
    for (int i = 0; i < damage; i++) {
        g.tiles[g.count++] = {Tile::Damage, sources[i].from, sources[i].slot};
    }
    g.tiles[g.count++] = {Tile::Poison, 0, 0};
    g.tiles[g.count++] = {Tile::Energy, 0, 0};
    g.tiles[g.count++] = {Tile::Experience, 0, 0};
    g.tiles[g.count++] = {Tile::Monarch, 0, 0};
    g.tiles[g.count++] = {Tile::Initiative, 0, 0};
    if (_game.rules().partner) g.tiles[g.count++] = {Tile::Partner, 0, 0};
    for (int slot = 0; slot < _game.taxCount(_selected); slot++) {
        g.tiles[g.count++] = {Tile::Tax, 0, slot};
    }
    g.columns = g.count <= 12 ? 4 : (g.count <= 15 ? 5 : 6);
    g.tileW = SCREEN_W / g.columns;
    g.tileH = (SCREEN_H - HEADER_H) / (g.count <= 8 ? 2 : 3);
    return g;
}

void Tracker::tapDetails(int x, int y) {
    if (seat(_selected).flipped) flipPoint(SCREEN_W, SCREEN_H, x, y);

    if (y < HEADER_H) {
        if (TURN_BUTTON.contains(x, y) && !_game.finished) {
            submit({Command::SetTurn, _selected, 0, 0, 0, 0});
            _screen = Screen::Board;
        } else if (DECK_BUTTON.contains(x, y) && !joined() && !_game.finished) {
            _page = 0;
            _screen = Screen::DeckPick;
        } else if (DONE_BUTTON.contains(x, y)) {
            _screen = Screen::Board;
        }
        return;
    }
    const Grid g = detailGrid();
    const int column = x / g.tileW;
    const int index = (y - HEADER_H) / g.tileH * g.columns + column;
    if (column >= g.columns || index >= g.count) return;

    const Tile& t = g.tiles[index];
    const int delta = (x % g.tileW) < g.tileW / 2 ? -1 : 1;
    const bool confirmed = _confirmPartnerOff;
    _confirmPartnerOff = false;
    switch (t.kind) {
        case Tile::Damage:
            submit({Command::Damage, _selected, t.from, t.slot, delta, 0});
            break;
        case Tile::Poison: submit({Command::Poison, _selected, 0, 0, delta, 0}); break;
        case Tile::Energy: submit({Command::Energy, _selected, 0, 0, delta, 0}); break;
        case Tile::Experience: submit({Command::Experience, _selected, 0, 0, delta, 0}); break;
        case Tile::Monarch:
            submit({Command::Monarch, _selected, 0, 0, _game.monarch == _selected ? 0 : 1, 0});
            break;
        case Tile::Initiative:
            submit({Command::Initiative, _selected, 0, 0, _game.initiative == _selected ? 0 : 1, 0});
            break;
        case Tile::Tax: submit({Command::Cast, _selected, 0, t.slot, delta, 0}); break;
        case Tile::Partner: {
            const bool on = _game.players[_selected].partner;
            // Erasing recorded damage or tax needs a second tap.
            if (on && !confirmed && _game.secondCommanderUsed(_selected)) {
                _confirmPartnerOff = true;
            } else {
                submit({Command::Partner, _selected, 0, 0, on ? 0 : 1, 0});
            }
            break;
        }
    }
}

enum MenuItem { MENU_BACK, MENU_END, MENU_DICE, MENU_DAYNIGHT, MENU_TOKENS, MENU_ITEMS };
static const char* const MENU_LABELS[MENU_ITEMS] = {"BACK TO GAME", "END GAME", "DICE",
                                                    "DAY/NIGHT", "TOKENS"};

Tracker::Rect Tracker::menuItem(int item) const {
    return {10 + item % 2 * 153, BAR_H + 4 + item / 2 * 39, 147, 34};
}

void Tracker::tapMenu(int x, int y) {
    for (int i = 0; i < MENU_ITEMS; i++) {
        if (!menuItem(i).contains(x, y)) continue;
        if (i == MENU_END && _game.finished) continue;
        if (i == MENU_TOKENS && !_tokens) continue;
        _confirming = -1;
        switch (i) {
            case MENU_BACK: _screen = Screen::Board; break;
            case MENU_END: openEndGame(); break;
            case MENU_DICE: openDice(); break;
            case MENU_DAYNIGHT:
                submit({Command::DayNight, 0, 0, 0, (_game.dayNight + 1) % 3, 0});
                break;
            case MENU_TOKENS: openTokens(); break;
        }
        return;
    }
}

// ---------------------------------------------------------------- settings

// The settings, then the two actions, as one list shown a page at a time.
static constexpr int SETTINGS_POWER = settings::ITEM_COUNT;  // also the confirm id
static constexpr int SETTINGS_UPDATE = settings::ITEM_COUNT + 1;
static constexpr int SETTINGS_ROWS = SETTINGS_UPDATE + 1;
static constexpr int ROWS_PER_PAGE = 5;
static constexpr int SETTINGS_PAGES = (SETTINGS_ROWS + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE;

// Row 0 is power off, then the settings, then the update.
static int rowItem(int row) {
    if (row == 0) return SETTINGS_POWER;
    if (row <= settings::ITEM_COUNT) return row - 1;
    return SETTINGS_UPDATE;
}

Tracker::Rect Tracker::settingRow(int row) const {
    return {10, 30 + (row % ROWS_PER_PAGE) * 34, 300, 31};
}

// Back on the left; previous and next page on the right.
static constexpr Tracker::Rect SETTINGS_BACK{6, FOOT_Y, 100, FOOT_H};
static constexpr Tracker::Rect SETTINGS_PREV{166, FOOT_Y, 72, FOOT_H};
static constexpr Tracker::Rect SETTINGS_NEXT{242, FOOT_Y, 72, FOOT_H};

void Tracker::tapSettings(int x, int y) {
    for (int row = _settingsPage * ROWS_PER_PAGE;
         row < SETTINGS_ROWS && row < (_settingsPage + 1) * ROWS_PER_PAGE; row++) {
        if (!settingRow(row).contains(x, y)) continue;
        const int i = rowItem(row);
        if (i == SETTINGS_POWER) {
            if (_confirming == SETTINGS_POWER) requestPowerOff();
            else _confirming = SETTINGS_POWER;
        } else if (i == SETTINGS_UPDATE) {
            _confirming = -1;
            openUpdate();
        } else {
            _config.next(i);
            _confirming = -1;
        }
        return;
    }
    if (SETTINGS_BACK.contains(x, y)) {
        _confirming = -1;
        leaveSideScreen();
    } else if (SETTINGS_PREV.contains(x, y) && _settingsPage > 0) {
        _settingsPage--;
        _confirming = -1;
    } else if (SETTINGS_NEXT.contains(x, y) && _settingsPage + 1 < SETTINGS_PAGES) {
        _settingsPage++;
        _confirming = -1;
    }
}

void Tracker::drawSettings() {
    for (int row = _settingsPage * ROWS_PER_PAGE;
         row < SETTINGS_ROWS && row < (_settingsPage + 1) * ROWS_PER_PAGE; row++) {
        const int i = rowItem(row);
        const Rect r = settingRow(row);
        const bool confirm = i == SETTINGS_POWER && _confirming == SETTINGS_POWER;
        uint32_t color = GREY;
        if (i == settings::LowPower && _config.lowPower()) color = 0x1F6B3Au;
        if (confirm) color = 0xA02020u;
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 6, color);
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.setTextColor(WHITE);
        _frame.setTextDatum(lgfx::middle_left);
        const char* title = i == SETTINGS_UPDATE ? "UPDATE FIRMWARE"
                            : i == SETTINGS_POWER ? (confirm ? "TAP AGAIN TO POWER OFF" : "POWER OFF")
                                                  : settings::option(i).title;
        _frame.drawString(title, r.x + 10, r.y + r.h / 2);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        _frame.setTextColor(YELLOW);
        _frame.setTextDatum(lgfx::middle_right);
        String value;
        if (i == SETTINGS_UPDATE) value = _upd ? _upd->version() : "";
        else if (i == SETTINGS_POWER) value = confirm ? "" : ">";
        else value = _config.name(i);
        _frame.drawString(value, r.x + r.w - 10, r.y + r.h / 2);
        _frame.setTextDatum(lgfx::middle_center);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, SETTINGS_BACK, "BACK", GREY);
    button(_frame, SETTINGS_PREV, "PREV", _settingsPage > 0 ? GREY : 0x181818u);
    button(_frame, SETTINGS_NEXT, "NEXT", _settingsPage + 1 < SETTINGS_PAGES ? GREY : 0x181818u);
    _frame.setFont(&fonts::Font2);
    _frame.setTextColor(0xA0A0A0u);
    _frame.drawString(String(_settingsPage + 1) + "/" + String(SETTINGS_PAGES), 136, FOOT_Y + FOOT_H / 2);
}

void Tracker::leaveSideScreen() { _screen = _inGame ? Screen::Board : Screen::Setup; }

// ---------------------------------------------------------------- link screen

enum LinkAction { HOST_TABLE = 1, FIND_TABLE, CHANGE_VIEW, STOP_LINK, LINK_BACK, LINK_PHONES,
                  JOIN_FIRST = 10 };

int Tracker::linkButtons(LinkButton* out) const {
    int n = 0;
    const auto add = [&](Rect r, const char* text, int action, uint32_t color) {
        out[n].r = r;
        snprintf(out[n].text, sizeof(out[n].text), "%s", text);
        out[n].action = action;
        out[n].color = color;
        n++;
    };
    // Phones sit beside BACK, since they join this board by Wi-Fi rather than by Bluetooth.
    const Rect back{164, FOOT_Y, 150, FOOT_H};
    const Rect phones{6, FOOT_Y, 150, FOOT_H};
    const LinkStatus* s = _link ? &_link->status() : nullptr;
    add(phones, "PHONES", LINK_PHONES, 0x1F4E8Cu);
    if (!s || !s->available) {
        add(back, "BACK", LINK_BACK, GREY);
        return n;
    }
    // Which player this board shows. Cycles through the table and each player.
    char viewText[28] = "SHOWS: WHOLE TABLE";
    if (_view >= 0) {
        snprintf(viewText, sizeof(viewText),
                 _game.rules().teams ? "SHOWS: TEAM %d" : "SHOWS: PLAYER %d", _view + 1);
    }
    switch (s->role) {
        case LinkStatus::Off:
            add({30, 82, 260, 40}, "HOST A TABLE", HOST_TABLE, PLAYER_COLORS[1]);
            add({30, 128, 260, 40}, "JOIN A TABLE", FIND_TABLE, PLAYER_COLORS[2]);
            break;
        case LinkStatus::Searching:
            for (int i = 0; i < s->foundCount && i < 3; i++) {
                char text[28];
                snprintf(text, sizeof(text), "JOIN TABLE %04X", s->found[i]);
                add({30, 68 + i * 42, 260, 36}, text, JOIN_FIRST + i, PLAYER_COLORS[2]);
            }
            add({FOOT_X, 164, FOOT_W, 32}, "CANCEL", STOP_LINK, GREY);
            break;
        case LinkStatus::Host:
        case LinkStatus::Client:
            add({30, 116, 260, 38}, viewText, CHANGE_VIEW, PLAYER_COLORS[3]);
            add({30, 160, 260, 36}, s->role == LinkStatus::Host ? "STOP HOSTING" : "LEAVE TABLE",
                STOP_LINK, GREY);
            break;
    }
    add(back, "BACK", LINK_BACK, GREY);
    return n;
}

void Tracker::tapLink(int x, int y) {
    LinkButton buttons[MAX_LINK_BUTTONS];
    const int n = linkButtons(buttons);
    for (int i = 0; i < n; i++) {
        if (!buttons[i].r.contains(x, y)) continue;
        const int action = buttons[i].action;
        if (action == LINK_BACK) {
            leaveSideScreen();
        } else if (action == LINK_PHONES) {
            _screen = Screen::Phones;
        } else if (action == HOST_TABLE) {
            _link->host();
        } else if (action == FIND_TABLE) {
            _link->search();
        } else if (action == STOP_LINK) {
            _link->leave();
        } else if (action == CHANGE_VIEW) {
            // -1 (table), then each player in turn.
            const int players = _inGame && !_game.solo() ? _game.count : game::MAX_PLAYERS;
            _view = _view + 1 < players ? _view + 1 : -1;
        } else if (action >= JOIN_FIRST && action - JOIN_FIRST < _link->status().foundCount) {
            _link->join(_link->status().found[action - JOIN_FIRST]);
        }
        return;
    }
}

void Tracker::drawLink() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString("LINK BOARDS", SCREEN_W / 2, 18);

    const auto line = [&](const char* text, int y, uint32_t color, bool big = false) {
        if (big) _frame.setFont(&fonts::FreeSans9pt7b);
        else _frame.setFont(&fonts::Font2);
        _frame.setTextColor(color);
        _frame.drawString(text, SCREEN_W / 2, y);
    };
    const LinkStatus* s = _link ? &_link->status() : nullptr;
    char text[48];
    const auto wifiLine = [&](int y) {
        if (!s) return;
        if (s->wifi) {
            char info[48];
            snprintf(info, sizeof(info), "Wi-Fi: %s", s->wifiName);
            line(info, y, 0x3A9BFFu);
        } else {
            line("No Wi-Fi: tables link by Bluetooth", y, 0xA0A0A0u);
        }
    };
    if (!s || !s->available) {
        line("Bluetooth could not start", 100, RED, true);
    } else if (s->role == LinkStatus::Off) {
        snprintf(text, sizeof(text), "This board is %04X", s->myId);
        line(text, 46, 0xA0A0A0u);
        line(s->notice, 64, RED);
        wifiLine(184);
    } else if (s->role == LinkStatus::Searching) {
        line(s->foundCount ? "Tap the table to join" : "Looking for tables...", 42, YELLOW, true);
        line("The host must have this screen open", 56, 0xA0A0A0u);
    } else if (s->role == LinkStatus::Host) {
        snprintf(text, sizeof(text), "Hosting TABLE %04X", s->myId);
        line(text, 46, YELLOW, true);
        snprintf(text, sizeof(text), "Boards joined: %d of %d", s->boards, MAX_LINKED);
        if (s->wifiBoards) {
            snprintf(text, sizeof(text), "Boards joined: %d of %d (%d Wi-Fi)", s->boards,
                     MAX_LINKED, s->wifiBoards);
        }
        line(text, 70, WHITE, true);
        line("New boards can join while this is open", 90, 0xA0A0A0u);
        wifiLine(106);
    } else {
        snprintf(text, sizeof(text), "Joined TABLE %04X", s->hostId);
        line(text, 46, YELLOW, true);
        snprintf(text, sizeof(text), s->viaWifi ? "Connected by Wi-Fi" : "Connected by Bluetooth");
        line(s->connected ? text : "Connecting...", 70, s->connected ? WHITE : RED, true);
        line("This board shows the host's game", 90, 0xA0A0A0u);
        wifiLine(106);
    }

    LinkButton buttons[MAX_LINK_BUTTONS];
    const int n = linkButtons(buttons);
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    for (int i = 0; i < n; i++) button(_frame, buttons[i].r, buttons[i].text, buttons[i].color);
}

void Tracker::startPicking() {
    _pickCount++;
    animatePick(_game.pickPlayer(esp_random()));
}

void Tracker::animatePick(int winner) {
    _picked = winner;
    _highlight = -1;
    _pickStep = 0;
    _pickSteps = _game.count * 4;
    _nextStepMs = millis();
    _screen = Screen::Picking;
}

// ---------------------------------------------------------------- drawing

void Tracker::button(LovyanGFX& g, const Rect& r, const char* label, uint32_t color) {
    g.fillRoundRect(r.x, r.y, r.w, r.h, 8, color);
    g.drawRoundRect(r.x, r.y, r.w, r.h, 8, WHITE);
    g.setTextColor(WHITE);
    g.drawString(label, r.x + r.w / 2, r.y + r.h / 2);
}

void Tracker::draw() {
    if (_screen != Screen::Phones) _phonesHotspot = false;  // it opens on home Wi-Fi again
    _frame.fillScreen(BLACK);
    _frame.setTextDatum(lgfx::middle_center);
    _frame.setTextSize(1);
    switch (_screen) {
        case Screen::Setup: drawSetup(); break;
        case Screen::Board:
        case Screen::Picking: drawBoard(); break;
        case Screen::Details: drawDetails(); break;
        case Screen::Menu: drawMenu(); break;
        case Screen::Phones: drawPhones(); break;
        case Screen::Tokens: drawTokens(); break;
        case Screen::Update: drawUpdate(); break;
        case Screen::Dice: drawDice(); break;
        case Screen::Wifi: drawWifi(); break;
        case Screen::WifiKeys: drawWifiKeys(); break;
        case Screen::Link: drawLink(); break;
        case Screen::Settings: drawSettings(); break;
        case Screen::EndGame: drawEndGame(); break;
        case Screen::Result: drawResult(); break;
        case Screen::Log: drawLog(); break;
        case Screen::Games: drawGames(); break;
        case Screen::DeckPick: drawDeckPick(); break;
        case Screen::PoweringOff:
            _frame.setTextColor(WHITE);
            _frame.setFont(&fonts::FreeSansBold12pt7b);
            _frame.drawString("POWERING OFF", SCREEN_W / 2, 90);
            _frame.setFont(&fonts::FreeSans9pt7b);
            _frame.drawString("Your game is saved.", SCREEN_W / 2, 132);
            _frame.drawString(!_config.wakeByButton() ? "Triple-tap the screen to turn it on."
                              : !_config.wakeByTaps() ? "Press the BOOT button to turn it on."
                                                      : "Triple-tap or press BOOT to turn on.",
                              SCREEN_W / 2, 158);
            break;
    }
    if (hasTopBar()) drawTopBar();
    if (sharePending()) drawSharePrompt();
    // A joined board that has lost its host can't change anything.
    if (joined() && !_link->status().connected &&
        (_screen == Screen::Board || _screen == Screen::Details || _screen == Screen::Setup)) {
        const int top = hasTopBar() ? BAR_H : 0;
        _frame.fillRect(70, top, 180, 18, 0xA02020u);
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(WHITE);
        _frame.drawString("LOOKING FOR HOST...", SCREEN_W / 2, top + 9);
    }
}

// ---------------------------------------------------------------- top bar

static const char* const TAB_LABELS[5] = {"MODE", "LINK", "LOG", "GAMES", "SETTINGS"};
static constexpr int TAB_X[6] = {0, 42, 78, 110, 162, 228};

bool Tracker::hasTopBar() const {
    switch (_screen) {
        case Screen::Menu:
        case Screen::Link:
        case Screen::Log:
        case Screen::Games:
        case Screen::Settings: return true;
        case Screen::Setup: return _step == SetupStep::Mode;
        default: return false;
    }
}

int Tracker::activeTab() const {
    switch (_screen) {
        case Screen::Link: return 1;
        case Screen::Log: return 2;
        case Screen::Games: return 3;
        case Screen::Settings: return 4;
        default: return 0;
    }
}

bool Tracker::tapTopBar(int x, int y) {
    if (y >= BAR_H) return false;
    for (int i = 0; i < 5; i++) {
        if (x < TAB_X[i] || x >= TAB_X[i + 1]) continue;
        _confirming = -1;
        switch (i) {
            case 0: leaveSideScreen(); break;
            case 1:
                if (_link) _screen = Screen::Link;
                break;
            case 2:
                _page = 0;
                _screen = Screen::Log;
                break;
            case 3:
                _page = 0;
                _screen = Screen::Games;
                break;
            case 4: _screen = Screen::Settings; break;
        }
        return true;
    }
    return true;  // the battery area: nothing to do, but nothing underneath either
}

void Tracker::drawTopBar() {
    _frame.fillRect(0, 0, SCREEN_W, BAR_H, BLACK);
    _frame.setFont(&fonts::Font2);
    _frame.setTextDatum(lgfx::middle_center);
    for (int i = 0; i < 5; i++) {
        const int w = TAB_X[i + 1] - TAB_X[i] - 3;
        const bool active = i == activeTab();
        _frame.fillRoundRect(TAB_X[i] + 1, 1, w, BAR_H - 3, 6, active ? 0x1F4E8Cu : GREY);
        if (active) _frame.drawRoundRect(TAB_X[i] + 1, 1, w, BAR_H - 3, 6, WHITE);
        _frame.setTextColor(active ? WHITE : 0xC0C0C0u);
        const char* label = i == 0 && _inGame ? "GAME" : TAB_LABELS[i];
        _frame.drawString(label, TAB_X[i] + 1 + w / 2, 12);
    }
    drawBattery(_frame, 226, 5);
    drawLinkMarks(284, 302, 5);
}

// ---------------------------------------------------------------- pick first

// Beside the round button, until the first turn has been picked.
bool Tracker::pickVisible() const {
    return _screen == Screen::Board && !_game.solo() && !_game.finished && _game.round == 0 &&
           !awaitingResult();
}

Tracker::Rect Tracker::pickButton() const {
    const Rect menu = menuButton();
    const int w = 108, h = 28;
    const int x = fullScreen() ? menu.x - 6 - w : menu.x + menu.w + 6;
    return {x, menu.y + MENU_R - h / 2, w, h};
}

void Tracker::drawSetup() {
    const bool mode = _step == SetupStep::Mode;
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    const char* heading = "CHOOSE A MODE";
    if (_step == SetupStep::SoloFormat) heading = "SOLO TRACKER";
    if (_step == SetupStep::Seats || _step == SetupStep::SoloCount || _step == SetupStep::Life) {
        heading = game::rulesFor(_setupFormat).name;
    }
    _frame.drawString(heading, SCREEN_W / 2, 18);

    if (_step != SetupStep::Mode) {
        const char* question = "Which format?";
        const char* note = nullptr;
        if (_step == SetupStep::Life) {
            question = "Starting life?";
        } else if (_step == SetupStep::Seats) {
            const bool teams = game::rulesFor(_setupFormat).teams;
            question = teams ? "How many teams?" : "How many players?";
        } else if (_step == SetupStep::SoloCount) {
            const bool commander = _setupFormat == game::Commander;
            question = commander ? "Opposing commanders?" : "How many opponents?";
            note = commander ? "A partner pair counts as 2" : "1 opponent: 25 life, more: 30";
        }
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.drawString(question, SCREEN_W / 2, note ? 56 : (_step == SetupStep::Seats ? 66 : (_step == SetupStep::Life ? 48 : 42)));
        if (note) {
            _frame.setFont(&fonts::Font2);
            _frame.setTextColor(0xA0A0A0u);
            _frame.drawString(note, SCREEN_W / 2, 80);
        }
    }

    if (!mode) {  // the top bar shows these on the mode screen
        drawBattery(_frame, 2, 1);
        drawLinkMarks(SCREEN_W - 42, SCREEN_W - 22, 1);
    }
    _frame.setTextDatum(lgfx::middle_center);

    Choice choices[MAX_CHOICES];
    const int n = setupChoices(choices);
    for (int i = 0; i < n; i++) {
        const Choice& ch = choices[i];
        _frame.fillRoundRect(ch.r.x, ch.r.y, ch.r.w, ch.r.h, 8, ch.color);
        _frame.drawRoundRect(ch.r.x, ch.r.y, ch.r.w, ch.r.h, 8, WHITE);
        _frame.setTextColor(WHITE);
        const int cx = ch.r.x + ch.r.w / 2, cy = ch.r.y + ch.r.h / 2;
        if (ch.note) {
            _frame.setFont(&fonts::FreeSansBold9pt7b);
            _frame.drawString(ch.title, cx, cy - 8);
            _frame.setFont(&fonts::Font2);
            _frame.drawString(ch.note, cx, cy + 12);
        } else {
            _frame.setFont(&fonts::FreeSansBold18pt7b);
            _frame.drawString(ch.title, cx, cy);
        }
    }

    _frame.setFont(&fonts::FreeSans9pt7b);
    if (!mode) {
        button(_frame, {FOOT_X, FOOT_Y, FOOT_W, FOOT_H}, "BACK", GREY);
    }
}

void Tracker::drawBoard() {
    for (int i = 0; i < _game.count; i++) {
        if (viewSeat() < 0 || viewSeat() == i) drawPanel(i);
    }
    if (_screen == Screen::Board) drawCenter();
}

void Tracker::drawCenter() {
    const Rect menu = menuButton();
    const int cx = menu.x + MENU_R, cy = menu.y + MENU_R;
    if (awaitingResult()) {
        const int x = fullScreen() ? SCREEN_W - 118 : cx - 56;
        _frame.fillRoundRect(x, cy - 16, 112, 32, 16, YELLOW);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        _frame.setTextColor(BLACK);
        _frame.drawString("END GAME?", x + 56, cy);
    } else {
        _frame.fillCircle(cx, cy, MENU_R, BLACK);
        _frame.drawCircle(cx, cy, MENU_R, WHITE);
        if (_game.round > 0) {
            _frame.setFont(&fonts::Font0);  // small enough to fit the circle
            _frame.setTextColor(0xA0A0A0u);
            _frame.drawString("ROUND", cx, cy - 9);
            _frame.setFont(&fonts::FreeSansBold9pt7b);
            _frame.setTextColor(WHITE);
            _frame.drawString(String(_game.round), cx, cy + 8);
        } else {
            for (int dy = -6; dy <= 6; dy += 6) {
                _frame.fillRect(cx - 8, cy + dy - 1, 17, 2, WHITE);
            }
        }
    }
    if (pickVisible()) {
        const Rect r = pickButton();
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 14, 0x1F4E8Cu);
        _frame.drawRoundRect(r.x, r.y, r.w, r.h, 14, WHITE);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        _frame.setTextColor(WHITE);
        _frame.drawString("PICK FIRST", r.x + r.w / 2, r.y + r.h / 2);
    }
    // The turn timer (tap to pause) at the right end of the middle line, with day or
    // night just left of it.
    int endX = fullScreen() ? menuButton().x - 6 : SCREEN_W - 3;
    // Before the first player is picked, the PICK FIRST button takes the right of the
    // menu button: put the tag on the left instead.
    if (pickVisible() && !fullScreen()) endX = menuButton().x - 6;
    if (timerShown()) {
        char text[16];
        const Rect r = timerPill(text, sizeof(text));
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 7,
                             turnOverTime() ? 0xA02020u : _timerPaused ? 0x8A6D00u : BLACK);
        _frame.setTextColor(WHITE);
        _frame.setTextDatum(lgfx::middle_center);
        _frame.drawString(text, r.x + r.w / 2, r.y + r.h / 2 + 1);
        endX = r.x - 4;
    }
    if (_game.dayNight) {
        const char* label = _game.dayNight == 1 ? "DAY" : "NIGHT";
        _frame.setFont(&fonts::Font2);
        const int w = _frame.textWidth(label) + 10;
        const int y = fullScreen() ? 4 : SCREEN_H / 2 - 8;
        _frame.fillRoundRect(endX - w, y, w, 17, 5, BLACK);
        _frame.setTextColor(WHITE);
        _frame.setTextDatum(lgfx::middle_left);
        _frame.drawString(label, endX - w + 5, y + 9);
        _frame.setTextDatum(lgfx::middle_center);
    }
    // The left end of the middle line is clear of every panel's contents.
    if (fullScreen()) drawBattery(_frame, 4, 4);
    else drawBattery(_frame, 2, SCREEN_H / 2 - 8);
}

// Tags for the monarch and the player holding the initiative, in the corner of the
// player's panel nearest the middle of the board (clear of the timer and battery).
void Tracker::drawBadges(LGFX_Sprite& panel, int player, int w, bool flipped, int areaX) {
    const int bw = 22, h = 18, gap = 3;
    int count = (_game.monarch == player) + (_game.initiative == player);
    if (!count) return;
    const int span = count * bw + (count - 1) * gap;
    const int centre = areaX + w / 2;
    int sx;  // left edge, as seen on the screen
    if (w > 200) sx = 36;                       // a full-width panel: past the battery
    else if (centre < SCREEN_W / 2 - 20) {      // right edge faces the middle
        const int edge = areaX + w - SCREEN_W / 2;
        sx = w - span - (edge > -30 ? 24 : 6);  // keep clear of the menu button
    } else {                                    // left edge faces the middle
        sx = areaX - SCREEN_W / 2 > -30 && areaX - SCREEN_W / 2 < 30 ? 24 : 6;
    }
    const auto badge = [&](char letter, uint32_t color) {
        const char text[2] = {letter, 0};
        const int x = flipped ? w - sx - bw : sx;
        panel.fillRoundRect(x, 4, bw, h, 5, color);
        panel.drawRoundRect(x, 4, bw, h, 5, BLACK);
        panel.setFont(&fonts::FreeSansBold9pt7b);
        panel.setTextColor(BLACK);
        panel.setTextDatum(lgfx::middle_center);
        panel.drawString(text, x + bw / 2, 4 + h / 2 - 1);
        sx += bw + gap;
    };
    if (_game.monarch == player) badge('M', YELLOW);
    if (_game.initiative == player) badge('I', 0x80D0FFu);
}

// Each panel is drawn upright in its own canvas, rotated for top-row players.
void Tracker::drawPanel(int player) {
    const Seat s = seat(player);
    const int w = s.area.w, h = s.area.h;
    const game::Player& p = _game.players[player];
    const char* out = _game.outReason(player);
    const bool picking = _screen == Screen::Picking;
    // A board showing one player stays lit and names whoever is highlighted.
    const bool alone = viewSeat() >= 0;
    const bool lit = picking && (alone || _highlight == player);
    const bool winner = lit && _pickStep >= _pickSteps;

    LGFX_Sprite panel(&_frame);
    panel.setPsram(true);
    panel.setColorDepth(16);
    if (!panel.createSprite(w, h)) return;
    if (s.flipped) panel.setRotation(2);

    uint32_t bg = out ? GREY : PLAYER_COLORS[player];
    if (picking && !lit) bg = GREY;
    if (lit) bg = PLAYER_COLORS[player];
    const bool active = !picking && _game.turn == player && !_game.finished && !_game.solo();
    const bool champion = _game.finished && _game.winner == player;
    if (_game.finished && !champion) bg = GREY;
    panel.fillScreen(bg);
    panel.drawRect(0, 0, w, h, BLACK);
    panel.drawRect(1, 1, w - 2, h - 2, lit ? YELLOW : BLACK);
    if (lit) panel.drawRect(2, 2, w - 4, h - 4, YELLOW);
    if (active || champion) {
        // Out of time on a turn: the border blinks red.
        const bool late = active && turnOverTime() && (turnSeconds() & 1);
        for (int t = 0; t < 4; t++) panel.drawRect(t, t, w - 2 * t, h - 2 * t, late ? RED : YELLOW);
    }
    panel.setTextDatum(lgfx::middle_center);

    const int middle = (h - STRIP_H) / 2 + 5;
    const bool wide = w >= 150;
    panel.setTextColor(WHITE);
    if (picking && alone && _highlight >= 0) {
        char who[12];
        _game.playerName(_highlight, who, sizeof(who));
        String text = who;
        if (winner) text = _highlight == player ? String("YOU GO FIRST") : text + " GOES FIRST";
        panel.setFont(&fonts::FreeSansBold18pt7b);
        panel.setTextColor(YELLOW);
        panel.drawString(text, w / 2, middle);
    } else if (winner) {
        panel.setFont(&fonts::FreeSansBold12pt7b);
        panel.setTextColor(YELLOW);
        panel.drawString(panel.textWidth("YOU GO FIRST") <= w - 12 ? "YOU GO FIRST" : "FIRST!",
                         w / 2, middle);
    } else {
        panel.setFont(wide ? &fonts::FreeSansBold24pt7b : &fonts::FreeSansBold18pt7b);
        float scale = wide && w >= 300 ? 1.4f : 1.0f;
        if (fullScreen()) scale = 2.0f;
        panel.setTextSize(scale);
        panel.drawString(String(p.life), w / 2, middle);
        panel.setTextSize(1);
        if (_lifeAt[player] && _lifeDelta[player]) {
            // Ghosted: the panel colour with a good measure of white mixed in.
            const uint32_t r = ((bg >> 16 & 255) + 2 * 255) / 3, g = ((bg >> 8 & 255) + 2 * 255) / 3,
                           b = ((bg & 255) + 2 * 255) / 3;
            char delta[8];
            snprintf(delta, sizeof(delta), "%+d", _lifeDelta[player]);
            panel.setFont(fullScreen() ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold12pt7b);
            panel.setTextColor((r << 16) | (g << 8) | b);
            // Just under the number, clear of the middle of the board.
            panel.drawString(delta, w / 2, middle + (fullScreen() ? 62 : wide ? 33 : 30));
        }
        panel.setFont(&fonts::FreeSansBold18pt7b);
        panel.setTextColor(0xD0D0D0u);
        panel.drawString("-", wide ? 20 : 11, middle);
        panel.drawString("+", w - (wide ? 20 : 11), middle);
    }
    if (!picking) drawBadges(panel, player, w, s.flipped, s.area.x);
    if (!picking) {
        // Near the strip: the menu button covers part of some panels' far edge.
        panel.setFont(&fonts::Font2);
        const int noteY = h - STRIP_H - 8;
        if (champion) {
            panel.setTextColor(YELLOW);
            panel.drawString("WINNER", w / 2, noteY);
        } else if (out) {
            panel.setTextColor(RED);
            panel.drawString(String("OUT: ") + out, w / 2, noteY);
        } else if (p.deck[0]) {
            panel.setTextColor(0xE0E0E0u);
            panel.drawString(p.deck, w / 2, noteY);
        }
    }

    // Black bar: name, then whichever counters this mode uses.
    const bool myTurn = _game.turn == player && !_game.finished && !picking;
    panel.fillRect(3, h - STRIP_H, w - 6, STRIP_H - 3, myTurn ? YELLOW : 0x181818u);
    panel.setFont(&fonts::Font2);
    panel.setTextColor(myTurn ? BLACK : WHITE);
    char name[12];
    _game.playerName(player, name, sizeof(name));
    String taxes;
    for (int slot = 0; slot < _game.taxCount(player); slot++) {
        if (slot) taxes += "/";
        taxes += String(p.tax(slot));
    }
    const auto describe = [&](bool named, const char* gap, const char* cmd, const char* psn,
                              const char* tax) {
        String text = named ? String(name) + gap : String();
        if (_game.rules().commanderDamage) {
            text += cmd + String(p.worstCommanderDamage()) + gap;
        }
        text += psn + String(p.poison);
        if (taxes.length()) text += gap + String(tax) + taxes;
        return text;
    };
    // Use the longest version that fits the panel.
    String summary = describe(true, "   ", "CMD ", "PSN ", "TAX ");
    if (panel.textWidth(summary) > w - 10) summary = describe(true, "  ", "C ", "P ", "T ");
    if (panel.textWidth(summary) > w - 10) summary = describe(true, " ", "C", "P", "T");
    if (panel.textWidth(summary) > w - 8) summary = describe(false, " ", "C", "P", "T");
    {
        // Energy and experience, when there are any and there is room.
        String extra;
        if (p.energy) extra += " E" + String(p.energy);
        if (p.experience) extra += " X" + String(p.experience);
        if (extra.length() && panel.textWidth(summary + extra) <= w - 10) summary += extra;
    }
    if (myTurn) {
        // "END TURN" comes first; add the counters when there is room.
        String text = String("END TURN   ") + summary;
        if (panel.textWidth(text) > w - 10) text = w >= 150 ? "TAP: END TURN" : "END TURN";
        summary = text;
    }
    panel.drawString(summary, w / 2, h - 13);
    // Chevron: swipe up from here.
    const int tip = h - STRIP_H + 4;
    for (int t = 0; t < 2; t++) {
        const uint32_t chevron = myTurn ? 0x604800u : 0xA0A0A0u;
        panel.drawLine(w / 2 - 9, tip + 5 + t, w / 2, tip + t, chevron);
        panel.drawLine(w / 2, tip + t, w / 2 + 9, tip + 5 + t, chevron);
    }

    // pushSprite copies the pixels as stored, so the rotation is preserved.
    panel.pushSprite(&_frame, s.area.x, s.area.y);
}

void Tracker::drawDetails() {
    LGFX_Sprite page(&_frame);
    page.setPsram(true);
    page.setColorDepth(16);
    if (!page.createSprite(SCREEN_W, SCREEN_H)) return;
    if (seat(_selected).flipped) page.setRotation(2);
    page.fillScreen(BLACK);
    page.setTextDatum(lgfx::middle_center);

    const game::Player& p = _game.players[_selected];
    page.fillRect(0, 0, SCREEN_W, HEADER_H - 3, PLAYER_COLORS[_selected]);
    page.setFont(&fonts::FreeSansBold9pt7b);
    page.setTextColor(WHITE);
    char name[12];
    _game.playerName(_selected, name, sizeof(name));
    page.drawString(String(name) + ":  " + String(p.life), 62, 12);
    // Under it: the deck, or why this player is out.
    page.setFont(&fonts::Font2);
    const char* reason = _game.outReason(_selected);
    page.setTextColor(reason ? YELLOW : WHITE);
    page.drawString(reason ? String("OUT: ") + reason : String(p.deck), 62, 30);
    page.setFont(&fonts::FreeSansBold9pt7b);
    if (!_game.finished) {
        button(page, TURN_BUTTON, "TURN", _game.turn == _selected ? 0x806000u : BLACK);
        if (!joined()) button(page, DECK_BUTTON, "DECK", BLACK);
    }
    button(page, DONE_BUTTON, "DONE", BLACK);

    const Grid g = detailGrid();
    const bool tall = g.tileH >= 90;
    const lgfx::IFont* bigFont = &fonts::FreeSansBold12pt7b;
    if (tall) bigFont = &fonts::FreeSansBold18pt7b;
    const int labelY = tall ? 15 : 11;
    const int valueY = tall ? 47 : 31;
    const int buttonY = g.tileH - (tall ? 20 : 13);

    for (int i = 0; i < g.count; i++) {
        const Tile& t = g.tiles[i];
        const int x = i % g.columns * g.tileW, y = HEADER_H + i / g.columns * g.tileH;
        const int cx = x + g.tileW / 2;

        String label, value;
        uint32_t color = GREY;
        bool lethal = false;
        switch (t.kind) {
            case Tile::Damage: {
                const int dmg = p.commanderDamage[t.from][t.slot];
                char text[16];
                _game.damageLabel({t.from, t.slot}, g.columns > 4, text, sizeof(text));
                label = text;
                value = String(dmg);
                color = PLAYER_COLORS[t.from];
                lethal = dmg >= game::LETHAL_COMMANDER_DAMAGE;
                break;
            }
            case Tile::Poison:
                label = "POISON";
                value = String(p.poison);
                lethal = p.poison >= _game.rules().lethalPoison;
                break;
            case Tile::Energy:
                label = "ENERGY";
                value = String(p.energy);
                break;
            case Tile::Experience:
                label = g.columns > 4 ? "EXP." : "EXPERIENCE";
                value = String(p.experience);
                break;
            case Tile::Monarch:
                label = "MONARCH";
                value = _game.monarch == _selected ? "YES" : "NO";
                if (_game.monarch == _selected) color = 0x806000u;
                break;
            case Tile::Initiative:
                label = g.columns > 4 ? "INIT." : "INITIATIVE";
                value = _game.initiative == _selected ? "YES" : "NO";
                if (_game.initiative == _selected) color = 0x806000u;
                break;
            case Tile::Tax:
                label = _game.taxLabel(_selected, t.slot);
                value = String(p.tax(t.slot));
                break;
            case Tile::Partner:
                label = _confirmPartnerOff ? "ERASE B?" : "PARTNER";
                value = _confirmPartnerOff ? "YES" : (p.partner ? "ON" : "OFF");
                if (_confirmPartnerOff) color = 0xA02020u;
                break;
        }

        page.fillRoundRect(x + 2, y + 2, g.tileW - 4, g.tileH - 4, 6, color);
        page.setFont(&fonts::Font2);
        page.setTextColor(WHITE);
        page.drawString(label, cx, y + labelY);
        page.setFont(bigFont);
        page.setTextColor(lethal ? YELLOW : WHITE);
        page.drawString(value, cx, y + valueY);
        page.setTextColor(WHITE);
        if (t.kind == Tile::Partner || t.kind == Tile::Monarch || t.kind == Tile::Initiative) {
            page.setFont(&fonts::Font2);
            page.drawString("tap", cx, y + buttonY);
        } else {
            page.drawString("-", x + g.tileW / 4, y + buttonY);
            page.drawString("+", x + g.tileW * 3 / 4, y + buttonY);
            page.drawFastVLine(cx, y + buttonY - (tall ? 12 : 8), tall ? 24 : 16, 0x909090u);
        }
    }

    page.pushSprite(&_frame, 0, 0);
}

void Tracker::drawMenu() {
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    for (int i = 0; i < MENU_ITEMS; i++) {
        if (i == MENU_END && _game.finished) continue;
        if (i == MENU_TOKENS && !_tokens) continue;
        const char* label = MENU_LABELS[i];
        uint32_t color = GREY;
        if (i == MENU_DAYNIGHT && _game.dayNight) {
            label = _game.dayNight == 1 ? "IT IS DAY" : "IT IS NIGHT";
            color = _game.dayNight == 1 ? 0x8A6D00u : 0x2A3A6Au;
        }
        button(_frame, menuItem(i), label, color);
    }
}

// Escapes the characters that are special in a Wi-Fi QR code.
static String wifiEscape(const String& text) {
    String out;
    for (char ch : text) {
        if (strchr("\\;,:\"", ch)) out += '\\';
        out += ch;
    }
    return out;
}

void Tracker::drawPhones() {
    _frame.setTextColor(WHITE);
    if (_config.lowPower()) {
        _frame.setFont(&fonts::FreeSans12pt7b);
        _frame.drawString("Phone Wi-Fi is off", SCREEN_W / 2, 90);
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.drawString("Turn off low power mode in Settings.", SCREEN_W / 2, 132);
        _frame.drawString("Tap screen to go back", SCREEN_W / 2, 200);
        return;
    }
    if (!_ssid.length()) {
        _frame.setFont(&fonts::FreeSans12pt7b);
        _frame.drawString("Wi-Fi could not start", SCREEN_W / 2, SCREEN_H / 2);
        return;
    }
    // On home Wi-Fi a phone on that network only needs the address; the other way is to
    // join the board's own hotspot.
    const bool online = _net && _net->homeState() == HomeNetwork::Connected;
    const bool home = online && !_phonesHotspot;
    // Scanning this opens the page, or joins the hotspot; a white border helps cameras.
    const String code = home ? "http://" + _net->homeAddress()
                             : "WIFI:T:WPA;S:" + wifiEscape(_ssid) + ";P:" + wifiEscape(_password) + ";;";
    _frame.fillRect(6, 38, 164, 164, WHITE);
    _frame.qrcode(code.c_str(), 14, 46, 148, 4);

    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString("CONNECT PHONES", SCREEN_W / 2, 18);

    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, SAME_WIFI_BUTTON, "SAME WI-FI", home ? 0x1F4E8Cu : GREY);
    button(_frame, BOARD_WIFI_BUTTON, "BOARD WI-FI", home ? GREY : 0x1F4E8Cu);

    const int cx = 245;
    const auto line = [&](const String& text, int y, const lgfx::IFont* font, uint32_t color) {
        _frame.setFont(font);
        _frame.setTextColor(color);
        _frame.drawString(text, cx, y);
    };
    if (home) {
        line("Scan, or browse to", 118, &fonts::Font2, YELLOW);
        line(_net->homeAddress(), 140, &fonts::FreeSansBold9pt7b, WHITE);
        line("on the Wi-Fi", 163, &fonts::Font2, 0xA0A0A0u);
        String name = _net->homeName();
        while (name.length() > 3 && _frame.textWidth(name) > 140) name.remove(name.length() - 1);
        line(name, 178, &fonts::Font2, 0xA0A0A0u);
    } else {
        line("Scan, or join", 106, &fonts::Font2, YELLOW);
        line(_ssid, 123, &fonts::FreeSansBold9pt7b, WHITE);
        line("password", 141, &fonts::Font2, 0xA0A0A0u);
        line(_password, 158, &fonts::FreeSansBold9pt7b, WHITE);
        line("then " + _url.substring(7), 177, &fonts::Font2, YELLOW);
    }
    if (_net) {
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        button(_frame, WIFI_BUTTON, "HOME WI-FI", 0x1F4E8Cu);
    }
    _frame.setFont(&fonts::Font2);
    _frame.setTextColor(0xA0A0A0u);
    _frame.drawString("Tap here to go back", 88, 218);
}

}  // namespace ui
