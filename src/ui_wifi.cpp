// The home Wi-Fi screens: status, a list of networks, and an on-screen keyboard.
#include "ui.h"
#include "ui_style.h"

namespace ui {
namespace {

enum KeyCode {
    KEY_SHIFT = -1,   // letters: abc <-> ABC; symbols: 123 <-> #+=
    KEY_DELETE = -2,
    KEY_SWITCH = -3,  // letters <-> numbers and symbols
    KEY_SPACE = -4,
    KEY_CANCEL = -5,
    KEY_OK = -6,
};

constexpr int thirdXWifi(int i) { return 6 + i * 104; }
constexpr int MAX_NAME = 32, MAX_PASSWORD = 63, MAX_GATEWAY_KEY = 11;
const Tracker::Rect GATEWAY_KEY_BUTTON{262, 3, 54, 28};
constexpr int KEY_TOP = 40, KEY_PITCH = 48, KEY_H = 44;

// Three rows of characters for each page.
const char* const PAGES[4][3] = {
    {"qwertyuiop", "asdfghjkl", "zxcvbnm"},
    {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"},
    {"1234567890", "-/:;()$&@\"", ".,?!'_#"},
    {"[]{}#%^*+=", "_\\|~<>`;:", ".,?!'\"/"},
};

constexpr uint32_t GREEN = 0x1F6B3Au;
constexpr uint32_t KEY_GREY = 0x505050u;

}  // namespace

// ---------------------------------------------------------------- status and list

void Tracker::tapWifi(int x, int y) {
    if (!_net) {
        _screen = Screen::Phones;
        return;
    }
    const Rect left{thirdXWifi(0), FOOT_Y, 100, FOOT_H}, middle{thirdXWifi(1), FOOT_Y, 100, FOOT_H},
        right{thirdXWifi(2), FOOT_Y, 100, FOOT_H};
    if (!_showList && _link && GATEWAY_KEY_BUTTON.contains(x, y)) {
        openKeyboard("Gateway key (shown on its setup page)", false);
        _typingKey = true;
        return;
    }
    if (right.contains(x, y)) {
        _confirmForget = false;
        if (_showList) _showList = false;
        else _screen = Screen::Phones;
        return;
    }
    if (_showList) {
        HomeNetwork::Found found[HomeNetwork::MAX_FOUND];
        const int n = _net->found(found, HomeNetwork::MAX_FOUND);
        for (int i = 0; i < n; i++) {
            if (!Rect{6, 34 + i * 32, 308, 30}.contains(x, y)) continue;
            _chosen = found[i].ssid;
            if (found[i].secure) {
                openKeyboard("Password for " + _chosen, false);
            } else {
                _net->joinHome(_chosen.c_str(), "");
                _showList = false;
            }
            return;
        }
        if (left.contains(x, y)) _net->scan();
        else if (middle.contains(x, y)) openKeyboard("Network name", true);
        return;
    }
    if (left.contains(x, y)) {
        _confirmForget = false;
        _net->scan();
        _showList = true;
    } else if (middle.contains(x, y) && _net->homeState() != HomeNetwork::None) {
        if (_confirmForget) {
            _net->forgetHome();
            _confirmForget = false;
        } else {
            _confirmForget = true;
        }
    }
}

void Tracker::drawWifi() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString(_showList ? "CHOOSE A NETWORK" : "HOME WI-FI", SCREEN_W / 2, 18);
    _frame.setFont(&fonts::FreeSans9pt7b);
    const auto say = [&](const String& text, int y, const lgfx::IFont* font, uint32_t color) {
        _frame.setFont(font);
        _frame.setTextColor(color);
        _frame.drawString(text, SCREEN_W / 2, y);
    };
    const auto fit = [&](String text, int width) {
        while (text.length() > 3 && _frame.textWidth(text) > width) {
            text.remove(text.length() - 1);
        }
        return text;
    };

    const Rect left{thirdXWifi(0), FOOT_Y, 100, FOOT_H}, middle{thirdXWifi(1), FOOT_Y, 100, FOOT_H},
        right{thirdXWifi(2), FOOT_Y, 100, FOOT_H};
    _frame.setFont(&fonts::FreeSans9pt7b);

    if (_showList) {
        HomeNetwork::Found found[HomeNetwork::MAX_FOUND];
        const int n = _net->found(found, HomeNetwork::MAX_FOUND);
        if (_net->scanning()) {
            say("Looking for networks...", 100, &fonts::FreeSans9pt7b, WHITE);
        } else if (n == 0) {
            say("No networks found.", 90, &fonts::FreeSans9pt7b, WHITE);
            say("Only 2.4 GHz networks show up.", 116, &fonts::Font2, 0xA0A0A0u);
        }
        for (int i = 0; i < n; i++) {
            const Rect row{6, 34 + i * 32, 308, 30};
            _frame.fillRoundRect(row.x, row.y, row.w, row.h, 6, GREY);
            _frame.setTextDatum(lgfx::middle_left);
            _frame.setFont(&fonts::FreeSans9pt7b);
            _frame.setTextColor(WHITE);
            _frame.drawString(fit(found[i].ssid, 200), row.x + 8, row.y + row.h / 2);
            _frame.setTextDatum(lgfx::middle_center);
            if (!found[i].secure) {
                _frame.setFont(&fonts::Font2);
                _frame.setTextColor(0x60E080u);
                _frame.drawString("OPEN", row.x + 232, row.y + row.h / 2);
            }
            const int bars = found[i].rssi > -55 ? 4 : found[i].rssi > -67 ? 3 : found[i].rssi > -78 ? 2 : 1;
            for (int b = 0; b < 4; b++) {
                const int h = 5 + b * 4;
                _frame.fillRect(row.x + 270 + b * 8, row.y + row.h - 6 - h, 6, h,
                                b < bars ? WHITE : 0x606060u);
            }
        }
        _frame.setFont(&fonts::FreeSans9pt7b);
        button(_frame, left, "RESCAN", GREY);
        button(_frame, middle, "TYPE", GREY);
        button(_frame, right, "BACK", GREY);
        return;
    }

    const String name = fit(_net->homeName(), 290);
    switch (_net->homeState()) {
        case HomeNetwork::None:
            say("Not set up", 62, &fonts::FreeSansBold12pt7b, WHITE);
            say("Join your home Wi-Fi and the board's page", 98, &fonts::Font2, 0xC0C0C0u);
            say("also opens from any phone or tablet on it.", 114, &fonts::Font2, 0xC0C0C0u);
            say("The board's own hotspot keeps working.", 138, &fonts::Font2, 0xC0C0C0u);
            break;
        case HomeNetwork::Connecting:
            say("Connecting...", 62, &fonts::FreeSansBold12pt7b, YELLOW);
            say(name, 98, &fonts::FreeSans9pt7b, WHITE);
            break;
        case HomeNetwork::Connected: {
            say("Connected", 52, &fonts::FreeSansBold12pt7b, 0x60E080u);
            say(name, 80, &fonts::FreeSans9pt7b, WHITE);
            say("Open on a phone on this Wi-Fi:", 108, &fonts::Font2, YELLOW);
            say("http://" + _net->homeAddress(), 132, &fonts::FreeSansBold9pt7b, WHITE);
            if (_net->homeHost().length()) {
                say("or http://" + _net->homeHost(), 158, &fonts::Font2, 0xC0C0C0u);
            }
            break;
        }
        case HomeNetwork::Offline:
            say("Not connected", 62, &fonts::FreeSansBold12pt7b, RED);
            say(name, 98, &fonts::FreeSans9pt7b, WHITE);
            say("Out of range or turned off. Still trying.", 126, &fonts::Font2, 0xC0C0C0u);
            break;
        case HomeNetwork::Failed:
            say("Couldn't join", 62, &fonts::FreeSansBold12pt7b, RED);
            say(name, 98, &fonts::FreeSans9pt7b, WHITE);
            say("Check the password and try again.", 126, &fonts::Font2, 0xC0C0C0u);
            break;
    }
    if (_link) {
        const uint8_t k = _link->status().gatewayKey;
        say(k == 0 ? "Gateway key not typed in yet (KEY)" : k == 2 ? "The gateway refused the key (KEY)"
                                                                     : "Gateway key is set",
            176, &fonts::Font2, k == 2 ? RED : 0x909090u);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        button(_frame, GATEWAY_KEY_BUTTON, "KEY", k == 1 ? GREY : 0x1F4E8Cu);
    }
    if (_net->knownCount() > 0) {
        say(String(_net->knownCount()) + (_net->knownCount() == 1 ? " network" : " networks") +
                " remembered, joined automatically",
            191, &fonts::Font2, 0x909090u);
    }
    _frame.setFont(&fonts::FreeSans9pt7b);
    button(_frame, left, "SCAN", 0x1F4E8Cu);
    if (_net->homeState() != HomeNetwork::None) {
        button(_frame, middle, _confirmForget ? "SURE?" : "FORGET", _confirmForget ? 0x8C2A2Au : GREY);
    }
    button(_frame, right, "BACK", GREY);
}

// ---------------------------------------------------------------- keyboard

void Tracker::openKeyboard(const String& title, bool isName) {
    _typingName = isName;
    _typingKey = false;
    _typed = "";
    _keyPage = 0;
    _keyError = nullptr;
    _chosen = isName ? String() : _chosen;
    _typed.reserve(MAX_PASSWORD);
    _keyTitle = title;
    _screen = Screen::WifiKeys;
}

int Tracker::keyboardKeys(Key* out) const {
    int n = 0;
    const auto add = [&](int x, int y, int w, const char* label, int code) {
        out[n] = {{x, y, w, KEY_H}, {}, code};
        snprintf(out[n].label, sizeof(out[n].label), "%s", label);
        n++;
    };
    const auto character = [&](int x, int y, char c) {
        const char text[2] = {c, 0};
        add(x, y, 30, text, c);
    };
    const char* const* rows = PAGES[_keyPage];
    for (int i = 0; rows[0][i]; i++) character(1 + i * 32, KEY_TOP, rows[0][i]);
    for (int i = 0; rows[1][i]; i++) character(17 + i * 32, KEY_TOP + KEY_PITCH, rows[1][i]);
    const int third = KEY_TOP + 2 * KEY_PITCH;
    add(1, third, 46, _keyPage >= 2 ? (_keyPage == 2 ? "#+=" : "123") : "^", KEY_SHIFT);
    for (int i = 0; rows[2][i]; i++) character(49 + i * 32, third, rows[2][i]);
    add(273, third, 46, "<-", KEY_DELETE);
    const int bottom = KEY_TOP + 3 * KEY_PITCH;
    add(1, bottom, 58, _keyPage >= 2 ? "abc" : "123", KEY_SWITCH);
    add(61, bottom, 124, "space", KEY_SPACE);
    add(187, bottom, 62, "X", KEY_CANCEL);
    add(251, bottom, 68, "OK", KEY_OK);
    return n;
}

void Tracker::tapWifiKeys(int x, int y) {
    Key keys[MAX_KEYS];
    const int n = keyboardKeys(keys);
    for (int i = 0; i < n; i++) {
        if (!keys[i].r.contains(x, y)) continue;
        const int limit = _typingKey ? MAX_GATEWAY_KEY : _typingName ? MAX_NAME : MAX_PASSWORD;
        _keyError = nullptr;
        switch (keys[i].code) {
            case KEY_SHIFT:
                _keyPage = _keyPage == 0 ? 1 : _keyPage == 1 ? 0 : _keyPage == 2 ? 3 : 2;
                break;
            case KEY_SWITCH: _keyPage = _keyPage >= 2 ? 0 : 2; break;
            case KEY_DELETE:
                if (_typed.length()) _typed.remove(_typed.length() - 1);
                break;
            case KEY_SPACE:
                if (static_cast<int>(_typed.length()) < limit) _typed += ' ';
                break;
            case KEY_CANCEL: _screen = Screen::Wifi; break;
            case KEY_OK: finishKeyboard(); break;
            default:
                if (static_cast<int>(_typed.length()) < limit) _typed += static_cast<char>(keys[i].code);
                // A capital letter is for one letter only, like on a phone.
                if (_keyPage == 1) _keyPage = 0;
                break;
        }
        return;
    }
}

void Tracker::finishKeyboard() {
    if (_typingKey) {
        if (!_link || !_link->setGatewayKey(_typed.c_str())) {
            _keyError = "A key is 10 letters and digits";
            return;
        }
        _typed = "";
        _typingKey = false;
        _screen = Screen::Wifi;
        return;
    }
    if (_typingName) {
        if (!_typed.length()) {
            _keyError = "Type the network's name";
            return;
        }
        _chosen = _typed;
        openKeyboard("Password for " + _chosen + " (blank if open)", false);
        return;
    }
    if (_typed.length() && _typed.length() < 8) {
        _keyError = "Wi-Fi passwords have 8 or more characters";
        return;
    }
    if (_net) _net->joinHome(_chosen.c_str(), _typed.c_str());
    _typed = "";
    _showList = false;
    _confirmForget = false;
    _netSeen = _net ? _net->revision() : 0;
    _screen = Screen::Wifi;
}

void Tracker::drawWifiKeys() {
    _frame.setTextColor(0xA0A0A0u);
    _frame.setFont(&fonts::Font2);
    _frame.setTextDatum(lgfx::middle_left);
    String title = _keyError ? String(_keyError) : _keyTitle;
    while (title.length() > 3 && _frame.textWidth(title) > 310) title.remove(title.length() - 1);
    _frame.setTextColor(_keyError ? RED : 0xA0A0A0u);
    _frame.drawString(title, 6, 7);

    _frame.drawRoundRect(4, 15, 312, 23, 5, WHITE);
    _frame.setFont(&fonts::FreeSans9pt7b);
    _frame.setTextColor(WHITE);
    String shown = _typed;
    bool cut = false;
    while (shown.length() > 1 && _frame.textWidth(shown) > 292) {
        shown.remove(0, 1);
        cut = true;
    }
    _frame.drawString((cut ? "<" : "") + shown + "_", 9, 27);

    _frame.setTextDatum(lgfx::middle_center);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    Key keys[MAX_KEYS];
    const int n = keyboardKeys(keys);
    for (int i = 0; i < n; i++) {
        uint32_t color = keys[i].code >= 0 ? GREY : KEY_GREY;
        if (keys[i].code == KEY_OK) color = GREEN;
        if (keys[i].code == KEY_CANCEL) color = 0x8C2A2Au;
        const Rect& r = keys[i].r;
        _frame.fillRoundRect(r.x, r.y, r.w, r.h, 6, color);
        _frame.setTextColor(WHITE);
        _frame.setFont(keys[i].label[1] ? &fonts::FreeSansBold9pt7b : &fonts::FreeSansBold12pt7b);
        _frame.drawString(keys[i].label, r.x + r.w / 2, r.y + r.h / 2);
    }
}

}  // namespace ui
