#pragma once
// What the Wi-Fi setup screens need from the board's Wi-Fi: joining the home
// network, so the web page is also reachable from it. The portal implements it.
#include <Arduino.h>

namespace ui {

class HomeNetwork {
public:
    enum State {
        None,        // no home network saved
        Connecting,
        Connected,
        Offline,     // saved, but not in range or not answering; still retrying
        Failed,      // the network just tried could not be joined
    };
    struct Found {
        char ssid[33];
        int rssi;
        bool secure;
    };
    static constexpr int MAX_FOUND = 5;

    virtual ~HomeNetwork() = default;
    virtual State homeState() = 0;
    // The saved network, or the one being tried (or that just failed).
    virtual String homeName() = 0;
    virtual int knownCount() = 0;      // networks remembered
    virtual String homeAddress() = 0;  // e.g. 192.168.1.23, while connected
    virtual String homeHost() = 0;     // e.g. mtglife-xxxx.local
    virtual void scan() = 0;
    virtual bool scanning() = 0;
    // Strongest first, each name once. Returns how many were written.
    virtual int found(Found* out, int most) = 0;
    // Tries a network; it is saved only once it works. Empty password = open.
    virtual bool joinHome(const char* ssid, const char* password) = 0;
    virtual void forgetHome() = 0;
    // The login of the network this board is on now (for sharing it). False if not on one.
    virtual bool homeLogin(String& ssid, String& password) = 0;
    // Changes whenever something the screen shows has changed.
    virtual uint32_t revision() = 0;
};

}  // namespace ui
