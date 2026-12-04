// The firmware update screen: the installed version, a check for a newer one, and install.
#include "ui.h"
#include "ui_style.h"

namespace ui {
namespace {

const Tracker::Rect ACTION{6, FOOT_Y, 150, FOOT_H};
const Tracker::Rect BACK{164, FOOT_Y, 150, FOOT_H};

}  // namespace

void Tracker::openUpdate() {
    _webUpdatePercent = -1;
    _updSeen = _upd ? _upd->revision() : 0;
    _screen = Screen::Update;
}

// Shown while a file sent from a phone or computer is being written.
void Tracker::showUpdateProgress(int percent) {
    _webUpdatePercent = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    _screen = Screen::Update;
}

void Tracker::tapUpdate(int x, int y) {
    if (_webUpdatePercent >= 0 || !_upd) return;  // busy: nothing to press
    const Updater::State state = _upd->state();
    if (state == Updater::Installing || state == Updater::Done) return;
    if (BACK.contains(x, y)) {
        _screen = Screen::Settings;
    } else if (ACTION.contains(x, y) && !_config.lowPower()) {  // no Wi-Fi in low power mode
        if (state == Updater::Available) _upd->install();
        else if (state != Updater::Checking) _upd->check();
    }
}

void Tracker::drawUpdate() {
    _frame.setTextColor(WHITE);
    _frame.setFont(&fonts::FreeSansBold12pt7b);
    _frame.drawString("UPDATE FIRMWARE", SCREEN_W / 2, 18);
    _frame.setFont(&fonts::FreeSans9pt7b);
    _frame.drawString(String("Installed: ") + (_upd ? _upd->version() : "unknown"), SCREEN_W / 2, 50);

    const auto bar = [&](int percent) {
        _frame.drawRoundRect(30, 112, 260, 20, 6, WHITE);
        _frame.fillRoundRect(32, 114, 256 * percent / 100, 16, 4, 0x50D060u);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        _frame.drawString(String(percent) + "%", SCREEN_W / 2, 150);
    };
    const auto note = [&](const char* text, int y, uint32_t color) {
        _frame.setFont(&fonts::FreeSans9pt7b);
        _frame.setTextColor(color);
        _frame.drawString(text, SCREEN_W / 2, y);
    };

    if (_webUpdatePercent >= 0) {
        note("Receiving the update...", 84, YELLOW);
        bar(_webUpdatePercent);
        note("Do not turn the board off", 180, 0xA0A0A0u);
        return;
    }
    if (!_upd) {
        note("Updates are not available", 100, RED);
        return;
    }
    // Low power mode turns the Wi-Fi off, so there is nothing to check or install with.
    if (_config.lowPower()) {
        note("The Wi-Fi is off", 84, RED);
        note("Low power mode turns it off.", 110, 0xA0A0A0u);
        note("Turn low power mode off in", 134, 0xA0A0A0u);
        note("Settings to check for updates.", 154, 0xA0A0A0u);
        _frame.setFont(&fonts::FreeSansBold9pt7b);
        button(_frame, ACTION, "CHECK", 0x181818u);
        button(_frame, BACK, "BACK", GREY);
        return;
    }
    const bool online = _net && _net->homeState() == HomeNetwork::Connected;
    const char* action = "CHECK";
    switch (_upd->state()) {
        case Updater::Idle:
            if (!online) {
                note("Join your home Wi-Fi first:", 84, YELLOW);
                note("PHONES, then HOME WI-FI", 104, 0xA0A0A0u);
            } else {
                note("Press CHECK to look for a newer one", 90, 0xA0A0A0u);
            }
            break;
        case Updater::Checking: note("Looking for updates...", 90, YELLOW); break;
        case Updater::UpToDate: note("You have the newest version", 90, 0x50D060u); break;
        case Updater::Available:
            note((String("Version ") + _upd->newest() + " is available").c_str(), 84, YELLOW);
            note("INSTALL downloads it and restarts", 110, 0xA0A0A0u);
            action = "INSTALL";
            break;
        case Updater::Installing:
            note("Downloading...", 84, YELLOW);
            bar(_upd->percent());
            note("Do not turn the board off", 180, 0xA0A0A0u);
            return;
        case Updater::Done:
            note("Installed. Restarting...", 100, 0x50D060u);
            return;
        case Updater::Failed:
            note(_upd->message(), 90, RED);
            break;
    }
    if (_net && _net->homeState() == HomeNetwork::Connected) {
        _frame.setFont(&fonts::Font2);
        _frame.setTextColor(0x909090u);
        _frame.drawString(String("Or send a file: http://") + _net->homeAddress() + "/update",
                          SCREEN_W / 2, 170);
    }
    _frame.setFont(&fonts::FreeSansBold9pt7b);
    button(_frame, ACTION, action, _upd->state() == Updater::Available ? 0x1F6B3Au : GREY);
    button(_frame, BACK, "BACK", GREY);
}

}  // namespace ui
