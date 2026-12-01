#pragma once
// The board's own Wi-Fi network and the web page for phones and tablets.
// Everything runs from handle() in the main loop, so web requests and touches
// never change the game at the same time.
#include <DNSServer.h>
#include <WebServer.h>

#include <functional>

#include "library.h"
#include "ui.h"

namespace web {

struct Reply {
    int status = 200;
    const char* type = "application/json";
    String body;
};

using Args = std::function<String(const char*)>;

class Portal {
public:
    Portal(ui::Tracker& tracker, lib::Library& library) : _tracker(tracker), _library(library) {}

    // Starts the hotspot and web server, and tells the tracker how to join.
    bool begin();
    // Turns the radio's Wi-Fi off. begin() turns it on again.
    void stop();
    bool running() const { return _running; }
    // Serves waiting requests. Returns true if one changed what the screen shows.
    bool handle();

    // One request for data or a change. The web server and the debug build's
    // USB commands both come through here.
    Reply request(bool post, const String& path, const Args& arg);

    String stateJson() const;
    bool command(const String& type, int player, int from, int slot, int value, uint32_t gameId);

private:
    bool setUp();
    Reply logReply();
    Reply decksReply();
    Reply outcome(bool ok, const char* error = nullptr, int id = 0);

    ui::Tracker& _tracker;
    lib::Library& _library;
    WebServer _server{80};
    DNSServer _dns;
    bool _running = false;
    bool _setUp = false;  // the hotspot has been configured once since startup
    String _ssid, _password, _address;
    bool _changed = false;
};

}  // namespace web
