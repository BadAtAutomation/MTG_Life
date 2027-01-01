#pragma once
// The board's own Wi-Fi network and the web page for phones and tablets.
// Everything runs from handle() in the main loop, so web requests and touches
// never change the game at the same time.
#include <DNSServer.h>
#include <WebServer.h>

#include <functional>

#include "library.h"
#include "homenet.h"
#include "ui.h"

namespace web {

struct Reply {
    int status = 200;
    const char* type = "application/json";
    String body;
};

using Args = std::function<String(const char*)>;

class Portal : public ui::HomeNetwork {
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

    // ---- joining the home Wi-Fi, so the page is also served there
    State homeState() override;
    String homeName() override;
    int knownCount() override { return _library.homeCount(); }
    String homeAddress() override { return _homeIp; }
    String homeHost() override { return _host; }
    void scan() override;
    bool scanning() override { return _scanning; }
    int found(Found* out, int most) override;
    bool joinHome(const char* ssid, const char* password) override;
    void forgetHome() override;
    bool homeLogin(String& ssid, String& password) override;
    uint32_t revision() override { return _revision; }
    // Joins the saved home network, or leaves it if none is saved.
    void applyHome();

    // A firmware file sent from a phone or computer. `progress` is told how far it is;
    // `beforeRestart` saves everything, just before the board restarts to use the update.
    void onUpdate(std::function<void(int)> progress, std::function<void()> beforeRestart) {
        _updateProgress = std::move(progress);
        _beforeRestart = std::move(beforeRestart);
    }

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
    std::function<void(int)> _updateProgress;
    std::function<void()> _beforeRestart;
    bool _updateOk = false;
    String _updateError;
    size_t _updateSize = 0;
    uint32_t _restartAtMs = 0;
    void handleUpload();

    void pollHome();
    void startMdns();
    void startSeek();
    void connectTo(int saved);
    enum class Uplink { None, Connecting, Connected, Offline };
    Uplink _uplink = Uplink::None;
    bool _tryingNew = false;  // the user chose it; saved only once it works
    bool _failed = false;
    bool _scanning = false;  // the user asked for the list
    bool _seeking = false;   // looking for a remembered network in range
    uint32_t _nextSeekMs = 0;
    uint32_t _pathMs = 0;  // last traffic to the router
    void keepReachable();
    int _rotate = 0;
    uint32_t _tryStartMs = 0;
    uint32_t _revision = 1;
    String _try, _tryPassword, _homeIp, _host;
};

}  // namespace web
