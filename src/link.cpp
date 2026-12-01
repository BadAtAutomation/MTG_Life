#include "link.h"

namespace net {
namespace {

const char* const SERVICE_UUID = "7b1e0001-5c2a-4f6e-9a3d-4d54474c4946";
const char* const TO_HOST_UUID = "7b1e0002-5c2a-4f6e-9a3d-4d54474c4946";
const char* const TO_CLIENTS_UUID = "7b1e0003-5c2a-4f6e-9a3d-4d54474c4946";

constexpr uint32_t HEARTBEAT_MS = 2000;      // host repeats the state this often
constexpr uint32_t HOST_SILENT_MS = 7000;    // client gives up and reconnects
constexpr uint32_t HELLO_WAIT_MS = 5000;     // host drops a peer that says nothing
constexpr uint32_t DENY_GRACE_MS = 600;      // lets the refusal arrive first
constexpr uint32_t FOUND_EXPIRY_MS = 5000;
constexpr uint32_t CONNECT_TIMEOUT_MS = 3000;
// An attempt can pause the screen, so failures are spaced out.
constexpr uint32_t RETRY_MS = 4000;
constexpr size_t NEEDED_MTU = wire::STATE_SIZE + 3;

}  // namespace

bool Link::begin() {
    _status.myId = static_cast<uint16_t>((ESP.getEfuseMac() >> 32) & 0xFFFF);
    _queue = xQueueCreate(24, sizeof(Event));
    char name[16];
    snprintf(name, sizeof(name), "MTGL-%04X", _status.myId);
    if (!_queue || !NimBLEDevice::init(name)) return false;
    NimBLEDevice::setMTU(255);

    _server = NimBLEDevice::createServer();
    _server->setCallbacks(this, false);
    _server->advertiseOnDisconnect(false);
    NimBLEService* service = _server->createService(SERVICE_UUID);
    service->createCharacteristic(TO_HOST_UUID, NIMBLE_PROPERTY::WRITE)->setCallbacks(this);
    _toClients = service->createCharacteristic(TO_CLIENTS_UUID, NIMBLE_PROPERTY::NOTIFY);
    service->start();
    _server->start();
    _status.available = true;

    _prefs.begin("mtglink", false);
    _prefs.getBytes("members", _members, sizeof(_members));
    _savedView = _prefs.getInt("view", -1);
    _tracker.setView(_savedView);
    const int role = _prefs.getInt("role", ui::LinkStatus::Off);
    _status.hostId = _prefs.getUShort("host", 0);
    if (role == ui::LinkStatus::Host) {
        _status.role = ui::LinkStatus::Host;
        advertise(false);
    } else if (role == ui::LinkStatus::Client && _status.hostId) {
        _status.role = ui::LinkStatus::Client;
        startScan();
    }
    return true;
}

// ---------------------------------------------------------------- user actions

void Link::host() {
    if (!_status.available) return;
    stopRadio();
    _status.role = ui::LinkStatus::Host;
    _status.notice = "";
    advertise(_tracker.linkScreenOpen());
    save();
}

void Link::search() {
    if (!_status.available) return;
    stopRadio();
    _status.role = ui::LinkStatus::Searching;
    _status.notice = "";
    _status.foundCount = 0;
    startScan();
}

void Link::join(uint16_t hostId) {
    if (_status.role != ui::LinkStatus::Searching) return;
    _status.role = ui::LinkStatus::Client;
    _status.hostId = hostId;
    _retryAtMs = millis();
    _status.connected = false;
    save();  // scanning carries on until the host is seen again
}

void Link::leave() {
    if (!_status.available) return;
    // Stopping a table forgets who had joined it.
    if (_status.role == ui::LinkStatus::Host) memset(_members, 0, sizeof(_members));
    stopRadio();
    _status.role = ui::LinkStatus::Off;
    _status.notice = "";
    save();
}

bool Link::send(const ui::Command& c) {
    if (_status.role != ui::LinkStatus::Client || !_status.connected || !_toHost) return false;
    uint8_t data[wire::COMMAND_SIZE];
    wire::encodeCommand(data, c);
    return _toHost->writeValue(data, sizeof(data), true);
}

// ---------------------------------------------------------------- radio

void Link::advertise(bool open) {
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->stop();
    NimBLEAdvertisementData main;
    main.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
    main.addServiceUUID(NimBLEUUID(SERVICE_UUID));
    NimBLEAdvertisementData extra;
    // Test company id, a marker, whether new boards may join, and the table id.
    uint8_t info[6] = {0xFF, 0xFF, 'M', static_cast<uint8_t>(open), 0, 0};
    wire::put16(info + 4, _status.myId);
    extra.setManufacturerData(info, sizeof(info));
    adv->setAdvertisementData(main);
    adv->setScanResponseData(extra);
    adv->enableScanResponse(true);
    adv->start();
    _advertisingOpen = open;
}

void Link::startScan() {
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(this, true);
    scan->setActiveScan(true);
    // Listening part of the time leaves room for the Wi-Fi hotspot.
    scan->setInterval(100);
    scan->setWindow(60);
    scan->setMaxResults(0);
    scan->start(0, false, true);
}

void Link::stopRadio() {
    NimBLEDevice::getScan()->stop();
    NimBLEDevice::getAdvertising()->stop();
    for (Peer& peer : _peers) {
        if (peer.used) _server->disconnect(peer.conn);
        peer = Peer();
    }
    _toHost = nullptr;
    if (_client && _client->isConnected()) _client->disconnect();
    _status.connected = false;
    _status.boards = 0;
    _status.foundCount = 0;
}

// ------------------------------------------------- callbacks (Bluetooth task)

void Link::post(Event::Type type, uint16_t conn, const uint8_t* data, size_t size) {
    Event e{};
    e.type = type;
    e.conn = conn;
    if (size > sizeof(e.data)) return;
    if (size) memcpy(e.data, data, size);
    e.size = size;
    xQueueSend(_queue, &e, 0);
}

void Link::onConnect(NimBLEServer*, NimBLEConnInfo& info) {
    post(Event::PeerIn, info.getConnHandle());
}

void Link::onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int) {
    post(Event::PeerOut, info.getConnHandle());
}

void Link::onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) {
    const NimBLEAttValue value = c->getValue();
    post(Event::Written, info.getConnHandle(), value.data(), value.size());
}

void Link::onResult(const NimBLEAdvertisedDevice* device) {
    if (!device->isAdvertisingService(NimBLEUUID(SERVICE_UUID))) return;
    const std::string info = device->getManufacturerData();
    if (info.size() != 6 || info[2] != 'M') return;
    Event e{};
    e.type = Event::Found;
    e.open = info[3] != 0;
    e.tableId = wire::get16(reinterpret_cast<const uint8_t*>(info.data()) + 4);
    e.address = *device->getAddress().getBase();
    // Scans repeat constantly, so never let them crowd out other events.
    if (uxQueueSpacesAvailable(_queue) > 8) xQueueSend(_queue, &e, 0);
}

void Link::onDisconnect(NimBLEClient*, int) { post(Event::HostLost, 0); }

// ---------------------------------------------------------------- main loop

Link::Change Link::handle() {
    _change = Nothing;
    if (!_status.available) return _change;
    Event e;
    // A limit keeps a busy radio from holding up touches.
    for (int i = 0; i < 16 && xQueueReceive(_queue, &e, 0) == pdTRUE; i++) process(e);
    const uint32_t now = millis();
    if (_status.role == ui::LinkStatus::Host) hostTick(now);
    else clientTick(now);
    if (_tracker.view() != _savedView) {
        _savedView = _tracker.view();
        _prefs.putInt("view", _savedView);
    }
    return _change;
}

void Link::process(const Event& e) {
    if (_status.role == ui::LinkStatus::Host) hostEvent(e);
    else clientEvent(e);
}

// ---------------------------------------------------------------- host

void Link::hostEvent(const Event& e) {
    Peer* found = nullptr;
    for (Peer& peer : _peers) {
        if (peer.used && peer.conn == e.conn) found = &peer;
    }
    if (e.type == Event::PeerIn) {
        for (Peer& peer : _peers) {
            if (peer.used) continue;
            peer.used = true;
            peer.accepted = false;
            peer.conn = e.conn;
            peer.dropAtMs = millis() + HELLO_WAIT_MS;
            // Advertising stops when someone connects. Restart it shortly.
            _nextAdvertiseMs = millis() + 300;
            return;
        }
        _server->disconnect(e.conn);  // full
        return;
    }
    if (!found) return;
    if (e.type == Event::PeerOut) {
        *found = Peer();
        _nextAdvertiseMs = millis() + 300;
        changed(Redraw);
    } else if (e.type == Event::Written && e.size) {
        if (e.data[0] == wire::HELLO && e.size == wire::HELLO_SIZE) {
            if (e.data[1] == wire::VERSION) greet(*found, wire::get16(e.data + 2));
        } else if (found->accepted) {
            ui::Command c;
            if (wire::decodeCommand(e.data, e.size, c) && _tracker.apply(c, found->boardId)) {
                changed(GameChanged);
            }
        }
    }
}

// New boards get in only while the host's Link screen is open.
void Link::greet(Peer& peer, uint16_t boardId) {
    if (isMember(boardId) || _tracker.linkScreenOpen()) {
        peer.accepted = true;
        peer.boardId = boardId;
        peer.dropAtMs = 0;
        remember(boardId);
        uint8_t data[wire::STATE_SIZE];
        wire::encodeState(data, _tracker.shared());
        sendState(peer, data);
        changed(Redraw);
    } else {
        const uint8_t denied = wire::DENIED;
        _toClients->notify(&denied, 1, peer.conn);
        peer.dropAtMs = millis() + DENY_GRACE_MS;
    }
}

void Link::sendState(const Peer& peer, const uint8_t* data) {
    // A packet that doesn't fit would arrive cut short, so don't send it.
    if (_server->getPeerMTU(peer.conn) >= NEEDED_MTU) {
        _toClients->notify(data, wire::STATE_SIZE, peer.conn);
    }
}

void Link::hostTick(uint32_t now) {
    int accepted = 0, connected = 0;
    for (Peer& peer : _peers) {
        if (!peer.used) continue;
        connected++;
        if (peer.accepted) accepted++;
        if (peer.dropAtMs && static_cast<int32_t>(now - peer.dropAtMs) >= 0) {
            _server->disconnect(peer.conn);
            peer.dropAtMs = now + DENY_GRACE_MS;  // until the disconnect is reported
        }
    }
    if (accepted != _status.boards) {
        _status.boards = accepted;
        changed(Redraw);
    }

    const bool open = _tracker.linkScreenOpen();
    const bool restart = _nextAdvertiseMs && static_cast<int32_t>(now - _nextAdvertiseMs) >= 0;
    if (connected < ui::MAX_LINKED &&
        (open != _advertisingOpen || restart ||
         (!_nextAdvertiseMs && !NimBLEDevice::getAdvertising()->isAdvertising()))) {
        _nextAdvertiseMs = 0;
        advertise(open);
    }

    // Send on every change, and repeat now and then in case a packet was lost.
    uint8_t data[wire::STATE_SIZE];
    wire::encodeState(data, _tracker.shared());
    if (memcmp(data, _lastState, sizeof(data)) == 0 && now - _lastSendMs < HEARTBEAT_MS) return;
    memcpy(_lastState, data, sizeof(data));
    _lastSendMs = now;
    for (const Peer& peer : _peers) {
        if (peer.used && peer.accepted) sendState(peer, data);
    }
}

// ---------------------------------------------------------------- client

void Link::clientEvent(const Event& e) {
    if (e.type == Event::Found) {
        if (_status.role == ui::LinkStatus::Searching && e.open) noteFound(e.tableId);
        if (_status.role == ui::LinkStatus::Client && e.tableId == _status.hostId && !_toHost &&
            static_cast<int32_t>(millis() - _retryAtMs) >= 0) {
            connectTo(e);
        }
    } else if (_status.role != ui::LinkStatus::Client) {
        return;
    } else if (e.type == Event::HostLost) {
        // A late report about an earlier connection must not end the new one.
        if (_client && _client->isConnected()) return;
        _toHost = nullptr;
        if (_status.connected) changed(Redraw);
        _status.connected = false;
        startScan();
    } else if (e.type == Event::Notified && e.size) {
        if (e.data[0] == wire::DENIED) {
            leave();
            _status.notice = "Refused. Open Link on the host.";
            changed(Redraw);
            return;
        }
        ui::Shared shared;
        if (!wire::decodeState(e.data, e.size, shared)) return;
        _lastHeardMs = millis();
        if (!_status.connected) {
            _status.connected = true;
            changed(Redraw);
        }
        if (_tracker.adopt(shared)) changed(GameChanged);
    }
}

void Link::connectTo(const Event& found) {
    NimBLEDevice::getScan()->stop();
    if (!_client) {
        _client = NimBLEDevice::createClient();
        _client->setClientCallbacks(this, false);
        _client->setConnectTimeout(CONNECT_TIMEOUT_MS);
    }
    // Blocks for a moment, but only once the host has just been seen.
    const NimBLEAddress address(found.address);
    if (_client->connect(address)) {
        NimBLERemoteService* service = _client->getService(SERVICE_UUID);
        NimBLERemoteCharacteristic* in =
            service ? service->getCharacteristic(TO_CLIENTS_UUID) : nullptr;
        NimBLERemoteCharacteristic* out =
            service ? service->getCharacteristic(TO_HOST_UUID) : nullptr;
        const auto received = [this](NimBLERemoteCharacteristic*, uint8_t* data, size_t size,
                                     bool) { post(Event::Notified, 0, data, size); };
        uint8_t hello[wire::HELLO_SIZE];
        wire::encodeHello(hello, _status.myId);
        if (in && out && in->subscribe(true, received) &&
            out->writeValue(hello, sizeof(hello), true)) {
            _toHost = out;
            _lastHeardMs = millis();
            return;
        }
        _client->disconnect();
    }
    _retryAtMs = millis() + RETRY_MS;
    startScan();
}

void Link::noteFound(uint16_t tableId) {
    int i = 0;
    while (i < _status.foundCount && _status.found[i] != tableId) i++;
    if (i == ui::MAX_FOUND) return;
    if (i == _status.foundCount) {
        _status.found[_status.foundCount++] = tableId;
        changed(Redraw);
    }
    _foundAtMs[i] = millis();
}

void Link::clientTick(uint32_t now) {
    if (_status.role == ui::LinkStatus::Searching) {
        // Drop tables that have stopped accepting boards or gone out of range.
        int kept = 0;
        for (int i = 0; i < _status.foundCount; i++) {
            if (now - _foundAtMs[i] > FOUND_EXPIRY_MS) continue;
            _status.found[kept] = _status.found[i];
            _foundAtMs[kept++] = _foundAtMs[i];
        }
        if (kept != _status.foundCount) {
            _status.foundCount = kept;
            changed(Redraw);
        }
    }
    if (_status.role != ui::LinkStatus::Client) return;
    if (_toHost && now - _lastHeardMs > HOST_SILENT_MS) {
        _toHost = nullptr;
        _status.connected = false;
        _client->disconnect();
        changed(Redraw);
        startScan();
    }
    if (!_toHost && !NimBLEDevice::getScan()->isScanning() &&
        !(_client && _client->isConnected())) {
        startScan();
    }
}

// ---------------------------------------------------------------- memory

bool Link::isMember(uint16_t boardId) const {
    for (uint16_t member : _members) {
        if (member == boardId && boardId) return true;
    }
    return false;
}

void Link::remember(uint16_t boardId) {
    int at = MAX_MEMBERS - 1;
    for (int i = 0; i < MAX_MEMBERS; i++) {
        if (_members[i] == boardId) {
            at = i;
            break;
        }
    }
    if (at == 0 && _members[0] == boardId) return;
    for (int i = at; i > 0; i--) _members[i] = _members[i - 1];
    _members[0] = boardId;
    _prefs.putBytes("members", _members, sizeof(_members));
}

void Link::save() {
    // A search that hasn't chosen a table isn't worth coming back to.
    const int role =
        _status.role == ui::LinkStatus::Searching ? ui::LinkStatus::Off : _status.role;
    _prefs.putInt("role", role);
    _prefs.putUShort("host", _status.hostId);
    _prefs.putBytes("members", _members, sizeof(_members));
}

}  // namespace net
