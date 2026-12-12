#pragma once
// Updating the firmware over Wi-Fi: from the newest GitHub release, or from a file sent
// by a phone or computer (see portal.cpp). Only one update runs at a time.
#include <Arduino.h>

#include "homenet.h"
#include "updater.h"

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "dev"
#endif

namespace ota {

constexpr const char* VERSION = FIRMWARE_VERSION;

// True while an update is being written, whichever way it started.
bool busy();
bool setBusy(bool on);  // returns false if it was already busy and `on` is true

// Starts writing an update of `size` bytes (the file with its signature on the end).
// Boards only install files signed with the project's key, whichever way they arrive.
bool beginUpdate(size_t size);
// Why the last update was refused, in a few words.
const char* updateError();

// Whether version text like "v1.2.0" is newer than "1.1.5".
bool newer(const char* candidate, const char* current);

class Service : public ui::Updater {
public:
    explicit Service(ui::HomeNetwork* net) : _net(net) {}

    State state() override { return _state; }
    const char* version() override { return VERSION; }
    const char* newest() override { return _newest; }
    const char* message() override { return _message; }
    int percent() override { return _percent; }
    void check() override;
    void install() override;
    uint32_t revision() override { return _revision; }

    // Set once an update has been written; the board should restart soon.
    bool restartPending() const { return _state == Done; }

private:
    static void run(void* self);
    void work();
    void checkRelease();
    bool checkOnce();
    void note(const char* text);
    void installRelease();
    void fail(const char* text);
    void set(State s) {
        _state = s;
        _revision++;
    }

    ui::HomeNetwork* _net;
    volatile State _state = Idle;
    volatile uint32_t _revision = 0;
    volatile int _percent = 0;
    bool _installing = false;  // what the worker has been asked to do
    char _newest[16] = "";
    char _url[256] = "";
    uint32_t _size = 0;
    char _message[64] = "";
};

}  // namespace ota
