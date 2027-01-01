#pragma once
// Bluetooth LE link between boards. Bluetooth callbacks run on another task, so
// they only queue what happened; handle() does the work in the main loop, where
// it is safe to change the game.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <WiFi.h>

#include "gwcrypto.h"
#include "homenet.h"
#include "protocol.h"
#include "ui.h"

namespace net {

class Link : public ui::LinkControls,
             private NimBLEServerCallbacks,
             private NimBLECharacteristicCallbacks,
             private NimBLEScanCallbacks,
             private NimBLEClientCallbacks {
public:
    explicit Link(ui::Tracker& tracker) : _tracker(tracker) {}

    // The home Wi-Fi. When it is up, tables are hosted and joined over it first,
    // and a gateway nearby can hand over its login. Optional.
    void setHomeNetwork(ui::HomeNetwork* home) { _home = home; }

    // Starts Bluetooth and goes back to hosting or joining as before.
    bool begin();
    // Drops connections before powering off. What this board was doing is
    // remembered, so it carries on after the next start.
    void shutdown() {
        if (_status.available) stopRadio();
    }

    enum Change { Nothing, Redraw, GameChanged };
    Change handle();

    const ui::LinkStatus& status() const override { return _status; }
    void host() override;
    void search() override;
    void join(uint16_t hostId) override;
    void leave() override;
    bool send(const ui::Command& c) override;
    bool setGatewayKey(const char* typed) override;
    void answerShare(bool yes) override;
#ifdef UI_DEBUG
    void debugShare() {
        _shareConn = 0xFFFE;
        _shareAtMs = millis();
        _status.shareAsking = true;
        _status.shareBoard = 0x3F2A;
        changed(GameChanged);
    }
#endif

private:
    struct Event {
        enum Type : uint8_t { PeerIn, PeerOut, Written, Found, HostLost, Notified, Gateway } type;
        uint16_t conn;
        uint16_t tableId;
        bool open;  // Found: accepting new boards
        bool wifi;  // Found: seen on the Wi-Fi network, at ip
        uint32_t ip;
        ble_addr_t address;  // Found: kept in the stack's own form
        uint8_t size;
        uint8_t data[wire::STATE_SIZE];
    };
    struct Peer {
        bool used = false;
        bool accepted = false;
        uint16_t conn = 0;
        uint16_t boardId = 0;
        uint32_t dropAtMs = 0;  // disconnect then, unless accepted first
        uint32_t heardMs = 0;   // Wi-Fi: when it last said anything
        uint8_t rx[wire::STATE_SIZE + 1] = {};  // Wi-Fi: a frame being received
        uint8_t rxSize = 0;
    };
    static constexpr int MAX_MEMBERS = 8;

    // Bluetooth task: queue only.
    void onConnect(NimBLEServer*, NimBLEConnInfo& info) override;
    void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int) override;
    void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override;
    void onResult(const NimBLEAdvertisedDevice* device) override;
    void onDisconnect(NimBLEClient*, int) override;
    void post(Event::Type type, uint16_t conn, const uint8_t* data = nullptr, size_t size = 0);

    // Main loop.
    void process(const Event& e);
    void hostEvent(const Event& e);
    void clientEvent(const Event& e);
    void hostTick(uint32_t now);
    void clientTick(uint32_t now);
    void greet(Peer& peer, uint16_t boardId);
    void sendState(const Peer& peer, const uint8_t* data);
    void connectTo(const Event& found);
    void noteFound(uint16_t tableId);
    void advertise(bool open);
    void startScan();

    // Wi-Fi. A frame is one length byte and then that many bytes of the same
    // messages Bluetooth carries.
    bool wifiUp() const { return _home && _home->homeState() == ui::HomeNetwork::Connected; }
    static bool isWifi(uint16_t conn) { return conn >= WIFI_CONN; }
    bool writeFrame(WiFiClient& c, const uint8_t* data, size_t size);
    bool readFrame(WiFiClient& c, uint8_t* buf, uint8_t& have, uint8_t* out, size_t& size);
    void wifiHostTick(uint32_t now);
    void dropPeer(Peer& peer);
    void connectTcp(const Event& found);
    void wifiClientTick(uint32_t now);
    void dropTcp();
    bool linked() const { return _toHost || _viaWifi; }
    static void discoverTask(void* self);
    void gatewayTick(uint32_t now);
    void fetchLogin(const Event& gateway);
    void stopRadio();
    bool isMember(uint16_t boardId) const;
    void remember(uint16_t boardId);
    void save();
    void changed(Change c) {
        if (c > _change) _change = c;
    }

    static constexpr uint16_t WIFI_CONN = 0x1000;  // Peer.conn of a Wi-Fi peer, plus its slot
    static constexpr uint16_t PORT = 4848;

    ui::Tracker& _tracker;
    ui::HomeNetwork* _home = nullptr;
    WiFiServer _tcpServer{PORT};
    WiFiClient _tcp[ui::MAX_LINKED];  // host: a board each, by Peer slot
    bool _listening = false;
    int8_t _openAdvertised = -1;  // what the Wi-Fi service says about new boards
    uint32_t _nextMdnsMs = 0;
    WiFiClient _tcpClient;  // client: the host
    bool _viaWifi = false;
    uint8_t _clientRx[wire::STATE_SIZE + 1] = {};
    uint8_t _clientRxSize = 0;
    uint32_t _bleAfterMs = 0;  // client: Bluetooth hosts wait while Wi-Fi gets the first go
    volatile bool _discover = false;
    NimBLEClient* _gwClient = nullptr;
    uint32_t _nextGatewayMs = 0;  // next Bluetooth look for a gateway
    char _gwName[28] = "";  // the gateway that gave this board its Wi-Fi login
    char _gwSsid[33] = "";  // ...and the network it was for
    uint32_t _nextStatusMs = 0;
    void refreshStatus(uint32_t now);
    void rememberGateway(const char* name, const char* ssid);
    // Passing on to joined boards which network the gateway gave.
    void tellGateway(uint32_t now);
    void hearGateway(const Event& e);
    uint32_t _nextTellMs = 0;
    // Sharing the host's Wi-Fi with a board that has none.
    void askForWifi();
    void offerShare(const Peer& peer, const uint8_t* pub);
    void receiveShare(const Event& e);
    void endShareAsk();
    void send(uint16_t conn, const uint8_t* data, size_t size);
    psa_key_id_t _askKey = 0;       // client: waiting for an answer
    uint8_t _askPub[65] = {};
    uint32_t _askAtMs = 0;
    bool _asked = false;
    uint16_t _shareConn = 0;        // host: who is asking
    uint8_t _sharePub[65] = {};
    uint32_t _shareAtMs = 0;
    uint8_t _gwSecret[32] = {};   // what the gateway key stands for
    bool _gwHasKey = false;
    uint32_t _nextFetchMs = 0;    // no new attempt to read a gateway before this
    ui::LinkStatus _status;
    Preferences _prefs;
    QueueHandle_t _queue = nullptr;

    NimBLEServer* _server = nullptr;
    NimBLECharacteristic* _toClients = nullptr;
    NimBLEClient* _client = nullptr;
    NimBLERemoteCharacteristic* _toHost = nullptr;

    Peer _peers[ui::MAX_LINKED];
    uint16_t _members[MAX_MEMBERS] = {};  // boards allowed to rejoin, newest first
    bool _advertisingOpen = false;
    uint32_t _nextAdvertiseMs = 0;
    uint8_t _lastState[wire::STATE_SIZE] = {};
    uint32_t _lastSendMs = 0;

    uint32_t _lastHeardMs = 0;
    uint32_t _retryAtMs = 0;  // no new connection attempt before this
    uint32_t _foundAtMs[ui::MAX_FOUND] = {};
    int _savedView = -1;
    Change _change = Nothing;
};

}  // namespace net
