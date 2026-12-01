#pragma once
// Bluetooth LE link between boards. Bluetooth callbacks run on another task, so
// they only queue what happened; handle() does the work in the main loop, where
// it is safe to change the game.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>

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

private:
    struct Event {
        enum Type : uint8_t { PeerIn, PeerOut, Written, Found, HostLost, Notified } type;
        uint16_t conn;
        uint16_t tableId;
        bool open;  // Found: accepting new boards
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
    void stopRadio();
    bool isMember(uint16_t boardId) const;
    void remember(uint16_t boardId);
    void save();
    void changed(Change c) {
        if (c > _change) _change = c;
    }

    ui::Tracker& _tracker;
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
