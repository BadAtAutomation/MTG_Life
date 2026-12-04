#pragma once
// What the update screen needs: the installed version, whether a newer one exists, and a
// way to fetch it. ota::Service implements it.
#include <stdint.h>

namespace ui {

class Updater {
public:
    enum State {
        Idle,
        Checking,
        UpToDate,
        Available,   // a newer version exists and can be installed
        Installing,
        Done,        // installed; the board restarts
        Failed,
    };

    virtual ~Updater() = default;
    virtual State state() = 0;
    virtual const char* version() = 0;  // installed
    virtual const char* newest() = 0;   // the latest release, once found
    virtual const char* message() = 0;  // why it failed
    virtual int percent() = 0;          // while installing
    virtual void check() = 0;
    virtual void install() = 0;
    // Changes whenever something the screen shows has changed.
    virtual uint32_t revision() = 0;
};

}  // namespace ui
