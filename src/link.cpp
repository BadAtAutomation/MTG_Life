#include "link.h"

#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <errno.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>
#include <mdns.h>

#include "gwcrypto.h"

namespace net {
namespace {

const char* const SERVICE_UUID = "7b1e0001-5c2a-4f6e-9a3d-4d54474c4946";
const char* const TO_HOST_UUID = "7b1e0002-5c2a-4f6e-9a3d-4d54474c4946";
const char* const TO_CLIENTS_UUID = "7b1e0003-5c2a-4f6e-9a3d-4d54474c4946";
// A gateway hands out the home Wi-Fi login (see gateway/main.cpp).
const char* const GATEWAY_UUID = "7b1e0010-5c2a-4f6e-9a3d-4d54474c4946";
const char* const LOGIN_UUID = "7b1e0011-5c2a-4f6e-9a3d-4d54474c4946";

constexpr uint32_t WIFI_FIRST_MS = 15000;    // Bluetooth hosts wait this long for Wi-Fi to find one
constexpr uint32_t GATEWAY_LOOK_MS = 4000;
constexpr uint32_t GATEWAY_EVERY_MS = 45000;
constexpr uint32_t GATEWAY_RETRY_MS = 60000;
constexpr uint32_t GATEWAY_ONLINE_MS = 300000;  // looking again while on Wi-Fi, if none is known
constexpr uint32_t MDNS_EVERY_MS = 3000;
constexpr uint32_t TCP_CONNECT_MS = 2500;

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
    NimBLEDevice::setSecurityAuth(false, false, true);  // for reading a gateway's login
    xTaskCreate(discoverTask, "mtgdisc", 6144, this, 1, nullptr);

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
    _prefs.getString("gwname", _gwName, sizeof(_gwName));
    _prefs.getString("gwssid", _gwSsid, sizeof(_gwSsid));
    {
        char key[gwcrypto::KEY_CHARS + 1];
        const String saved = _prefs.getString("gwkey", "");
        _gwHasKey = gwcrypto::normalize(saved.c_str(), key) && gwcrypto::derive(key, _gwSecret);
        _status.gatewayKey = _gwHasKey ? 1 : 0;
    }
    _savedView = _prefs.getInt("view", -1);
    _tracker.setView(_savedView);
    const int role = _prefs.getInt("role", ui::LinkStatus::Off);
    _status.hostId = _prefs.getUShort("host", 0);
    if (role == ui::LinkStatus::Host) {
        _status.role = ui::LinkStatus::Host;
        advertise(false);
    } else if (role == ui::LinkStatus::Client && _status.hostId) {
        _status.role = ui::LinkStatus::Client;
        _bleAfterMs = millis() + WIFI_FIRST_MS;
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
    _bleAfterMs = millis() + WIFI_FIRST_MS;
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
    if (_status.role != ui::LinkStatus::Client || !_status.connected || !linked()) return false;
    uint8_t data[wire::COMMAND_SIZE];
    wire::encodeCommand(data, c);
    if (_viaWifi) return writeFrame(_tcpClient, data, sizeof(data));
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
    // While Wi-Fi gets the first go, Bluetooth scanning would only get in its way.
    if (_status.role == ui::LinkStatus::Client && wifiUp() &&
        static_cast<int32_t>(millis() - _bleAfterMs) < 0) {
        return;
    }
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
        if (peer.used) dropPeer(peer);
        peer = Peer();
    }
    if (_listening) {
        _tcpServer.end();
        mdns_service_remove("_mtglife", "_tcp");
        _listening = false;
        _openAdvertised = -1;
    }
    dropTcp();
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
    if (device->isAdvertisingService(NimBLEUUID(GATEWAY_UUID))) {
        Event g{};
        g.type = Event::Gateway;
        g.address = *device->getAddress().getBase();
        const std::string name = device->getName();
        g.size = std::min<size_t>(name.size(), sizeof(_gwName) - 1);
        memcpy(g.data, name.data(), g.size);
        if (uxQueueSpacesAvailable(_queue) > 8) xQueueSend(_queue, &g, 0);
        return;
    }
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
    gatewayTick(now);
    refreshStatus(now);
    if (_status.role == ui::LinkStatus::Host) hostTick(now);
    else clientTick(now);
    if (_tracker.view() != _savedView) {
        _savedView = _tracker.view();
        _prefs.putInt("view", _savedView);
    }
    return _change;
}

void Link::process(const Event& e) {
    if (e.type == Event::Gateway) {
        fetchLogin(e);
        return;
    }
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
            if (found->accepted && isWifi(found->conn)) return;  // just a keep-alive
            if (e.data[1] == wire::VERSION) greet(*found, wire::get16(e.data + 2));
        } else if (found->accepted && e.data[0] == wire::WIFI_ASK) {
            if (e.size == wire::WIFI_ASK_SIZE) offerShare(*found, e.data + 1);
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
        if (isWifi(peer.conn)) {
            writeFrame(_tcp[peer.conn - WIFI_CONN], &denied, 1);
        } else {
            _toClients->notify(&denied, 1, peer.conn);
        }
        peer.dropAtMs = millis() + DENY_GRACE_MS;
    }
}

void Link::sendState(const Peer& peer, const uint8_t* data) {
    if (isWifi(peer.conn)) {
        writeFrame(_tcp[peer.conn - WIFI_CONN], data, wire::STATE_SIZE);
        return;
    }
    // A packet that doesn't fit would arrive cut short, so don't send it.
    if (_server->getPeerMTU(peer.conn) >= NEEDED_MTU) {
        _toClients->notify(data, wire::STATE_SIZE, peer.conn);
    }
}

void Link::hostTick(uint32_t now) {
    wifiHostTick(now);
    if (_status.shareAsking) {
        bool here = _shareConn == 0xFFFE;  // 0xFFFE: the test hook's pretend board
        for (const Peer& peer : _peers) here = here || (peer.used && peer.conn == _shareConn);
        if (!here || static_cast<int32_t>(now - _shareAtMs) > 60000) {  // they left, or nobody answered
            _status.shareAsking = false;
            changed(Redraw);
        }
    }
    int accepted = 0, connected = 0;
    for (Peer& peer : _peers) {
        if (!peer.used) continue;
        connected++;
        if (peer.accepted) accepted++;
        if (peer.dropAtMs && static_cast<int32_t>(now - peer.dropAtMs) >= 0) {
            const bool wifi = isWifi(peer.conn);
            dropPeer(peer);
            if (wifi) {
                peer = Peer();
                changed(Redraw);
                continue;
            }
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

    tellGateway(now);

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

// A board that joined may have this network from somewhere other than the gateway
// (shared from here, or typed in), and can't tell that it is the gateway's.
void Link::tellGateway(uint32_t now) {
    if (!_status.gateway[0] || static_cast<int32_t>(now - _nextTellMs) < 0) return;
    _nextTellMs = now + 5000;
    const size_t ssid = strlen(_gwSsid), name = strlen(_gwName);
    uint8_t message[2 + sizeof(_gwSsid) + sizeof(_gwName)];
    message[0] = wire::GATEWAY;
    message[1] = static_cast<uint8_t>(ssid);
    memcpy(message + 2, _gwSsid, ssid);
    memcpy(message + 2 + ssid, _gwName, name);
    for (const Peer& peer : _peers) {
        if (peer.used && peer.accepted) send(peer.conn, message, 2 + ssid + name);
    }
}

// Remembered only if this board is on that same network.
void Link::hearGateway(const Event& e) {
    if (e.size < 2 || !wifiUp()) return;
    const size_t length = e.data[1];
    char ssid[sizeof(_gwSsid)] = "", name[sizeof(_gwName)] = "";
    if (length >= sizeof(ssid) || 2 + length > e.size) return;
    memcpy(ssid, e.data + 2, length);
    memcpy(name, e.data + 2 + length, std::min<size_t>(e.size - 2 - length, sizeof(name) - 1));
    if (_home->homeName() != ssid) return;
    if (strcmp(ssid, _gwSsid) || strcmp(name, _gwName)) rememberGateway(name, ssid);
}

// ---------------------------------------------------------------- sharing Wi-Fi

void Link::send(uint16_t conn, const uint8_t* data, size_t size) {
    if (isWifi(conn)) {
        writeFrame(_tcp[conn - WIFI_CONN], data, size);
    } else if (_server->getPeerMTU(conn) >= size + 3) {
        _toClients->notify(data, size, conn);
    }
}

// Host: a joined board that has no Wi-Fi asks for ours. The owner of this board decides.
void Link::offerShare(const Peer& peer, const uint8_t* pub) {
    if (!wifiUp() || isWifi(peer.conn) || _status.shareAsking) return;
    memcpy(_sharePub, pub, sizeof(_sharePub));
    _shareConn = peer.conn;
    _shareAtMs = millis();
    _status.shareAsking = true;
    _status.shareBoard = peer.boardId;
    changed(GameChanged);  // wakes the screen
}

void Link::answerShare(bool yes) {
    if (!_status.shareAsking) return;
    _status.shareAsking = false;
    changed(Redraw);
    String ssid, password;
    if (!yes) return;
    if (!_home || !_home->homeLogin(ssid, password)) {
        Serial.println("Share: this board's own login is not available");
        return;
    }
    uint8_t pub[gwcrypto::PUB_SIZE], secret[32];
    const psa_key_id_t mine = gwcrypto::newPair(pub);
    if (!mine) return;
    const bool ok = gwcrypto::agree(mine, _sharePub, _sharePub, pub, secret);
    psa_destroy_key(mine);
    if (!ok) return;
    JsonDocument doc;
    doc["s"] = ssid;
    doc["p"] = password;
    String text;
    serializeJson(doc, text);
    uint8_t message[1 + gwcrypto::PUB_SIZE + 112 + gwcrypto::OVERHEAD];
    if (text.length() > 112) return;  // 32 + 63 characters and the JSON around them fit
    message[0] = wire::WIFI_LOGIN;
    memcpy(message + 1, pub, sizeof(pub));
    if (!gwcrypto::seal(secret, reinterpret_cast<const uint8_t*>(text.c_str()), text.length(),
                        message + 1 + gwcrypto::PUB_SIZE)) {
        return;
    }
    send(_shareConn, message, 1 + gwcrypto::PUB_SIZE + text.length() + gwcrypto::OVERHEAD);
    Serial.printf("Share: sent the login (%u bytes), mtu %u\n",
                  static_cast<unsigned>(1 + gwcrypto::PUB_SIZE + text.length() + gwcrypto::OVERHEAD),
                  static_cast<unsigned>(_server->getPeerMTU(_shareConn)));
}

// Client: asks the host to share its Wi-Fi, with a throwaway public key for the answer.
void Link::askForWifi() {
    endShareAsk();
    uint8_t message[wire::WIFI_ASK_SIZE];
    _askKey = gwcrypto::newPair(_askPub);
    if (!_askKey) return;
    message[0] = wire::WIFI_ASK;
    memcpy(message + 1, _askPub, sizeof(_askPub));
    const bool written = _toHost && _toHost->writeValue(message, sizeof(message), true);
    Serial.printf("Share: asked the host, written=%d\n", written);
    if (!written) {
        endShareAsk();
        return;
    }
    _askAtMs = millis();
    _status.notice = "Asked the host to share its Wi-Fi";
    changed(Redraw);
}

void Link::endShareAsk() {
    if (_askKey) Serial.println("Share: question ended");
    if (_askKey) psa_destroy_key(_askKey);
    _askKey = 0;
}

void Link::receiveShare(const Event& e) {
    Serial.printf("Share: answer of %u bytes, asking=%d\n", e.size, _askKey != 0);
    if (!_askKey || e.size < 1 + gwcrypto::PUB_SIZE + gwcrypto::OVERHEAD + 2) return;
    const uint8_t* hostPub = e.data + 1;
    uint8_t secret[32], text[130];
    const size_t sealed = e.size - 1 - gwcrypto::PUB_SIZE;
    if (sealed > sizeof(text) + gwcrypto::OVERHEAD ||
        !gwcrypto::agree(_askKey, hostPub, _askPub, hostPub, secret)) {
        return;
    }
    const int size = gwcrypto::open(secret, e.data + 1 + gwcrypto::PUB_SIZE, sealed, text);
    JsonDocument doc;
    if (size <= 0 || deserializeJson(doc, text, size) || !doc["s"].is<const char*>()) {
        Serial.println("Share: the answer would not open");
        return;
    }
    endShareAsk();
    if (_home && _home->homeState() == ui::HomeNetwork::None &&
        _home->joinHome(doc["s"].as<const char*>(), doc["p"] | "")) {
        _status.notice = "Joining the host's Wi-Fi";
    }
    changed(Redraw);
}

// ---------------------------------------------------------------- client

void Link::clientEvent(const Event& e) {
    if (e.type == Event::Found) {
        if (_status.role == ui::LinkStatus::Searching && e.open) noteFound(e.tableId);
        // Bluetooth hosts wait while Wi-Fi gets the first go.
        const bool waiting = !e.wifi && wifiUp() && static_cast<int32_t>(millis() - _bleAfterMs) < 0;
        if (_status.role == ui::LinkStatus::Client && e.tableId == _status.hostId && !waiting &&
            static_cast<int32_t>(millis() - _retryAtMs) >= 0) {
            // Wi-Fi is better than Bluetooth, so a board on Bluetooth moves over when it can.
            if (e.wifi && !_viaWifi) connectTcp(e);
            else if (!e.wifi && !linked()) connectTo(e);
        }
    } else if (_status.role != ui::LinkStatus::Client) {
        return;
    } else if (e.type == Event::HostLost) {
        // A late report about an earlier connection must not end the new one.
        if (_viaWifi || (_client && _client->isConnected())) return;
        _toHost = nullptr;
        if (_status.connected) changed(Redraw);
        _status.connected = false;
        _bleAfterMs = millis() + WIFI_FIRST_MS;
        startScan();
    } else if (e.type == Event::Notified && e.size) {
        if (e.data[0] == wire::WIFI_LOGIN) {
            receiveShare(e);
            return;
        }
        if (e.data[0] == wire::GATEWAY) {
            _lastHeardMs = millis();
            hearGateway(e);
            return;
        }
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
    wifiClientTick(now);
    if (_status.role != ui::LinkStatus::Client) {
        endShareAsk();
        return;
    }
    if (!_status.connected) _asked = false;
    if (_status.connected && _toHost && !_viaWifi && !_asked && _home &&
        _home->homeState() == ui::HomeNetwork::None) {
        _asked = true;  // one ask per connection; the host decides
        askForWifi();
    }
    if (_askKey && static_cast<int32_t>(now - _askAtMs) > 120000) {
        endShareAsk();
        _status.notice = "The host did not share its Wi-Fi";
        changed(Redraw);
    }
    if (linked() && static_cast<int32_t>(now - _lastHeardMs) > static_cast<int32_t>(HOST_SILENT_MS)) {
        if (_viaWifi) {
            dropTcp();
        } else {
            _toHost = nullptr;
            _client->disconnect();
        }
        _status.connected = false;
        _bleAfterMs = now + WIFI_FIRST_MS;
        changed(Redraw);
        startScan();
    }
    if (!linked() && !NimBLEDevice::getScan()->isScanning() &&
        !(_client && _client->isConnected())) {
        startScan();
    }
}

// ---------------------------------------------------------------- Wi-Fi

// Mesh routers forget where a quiet board is and then drop packets meant for it. A little
// traffic to the router now and then keeps the way open.
static void keepPathOpen() {
    static WiFiUDP udp;
    if (udp.beginPacket(WiFi.gatewayIP(), 9)) {
        udp.write(static_cast<uint8_t>(0));
        udp.endPacket();
    }
}

bool Link::writeFrame(WiFiClient& c, const uint8_t* data, size_t size) {
    if (c.fd() < 0 || size > wire::STATE_SIZE) return false;
    uint8_t frame[wire::STATE_SIZE + 1];
    frame[0] = static_cast<uint8_t>(size);
    memcpy(frame + 1, data, size);
    return c.write(frame, size + 1) == size + 1;
}

// Collects bytes; returns true once a whole frame is in `out`.
bool Link::readFrame(WiFiClient& c, uint8_t* buf, uint8_t& have, uint8_t* out, size_t& size) {
    while (c.available()) {
        const int b = c.read();
        if (b < 0) break;
        if (have == 0 && (b == 0 || b > wire::STATE_SIZE)) continue;  // not a frame start
        buf[have++] = static_cast<uint8_t>(b);
        if (have == buf[0] + 1) {
            size = buf[0];
            memcpy(out, buf + 1, size);
            have = 0;
            return true;
        }
    }
    return false;
}

void Link::dropPeer(Peer& peer) {
    if (isWifi(peer.conn)) _tcp[peer.conn - WIFI_CONN].stop();
    else _server->disconnect(peer.conn);
}

void Link::dropTcp() {
    _tcpClient.stop();
    _viaWifi = false;
    _clientRxSize = 0;
}

// Host: listens while the home network is up, shows itself by mDNS, takes boards.
void Link::wifiHostTick(uint32_t now) {
    const bool up = wifiUp();
    if (up && !_listening) {
        _tcpServer.begin();
        _tcpServer.setNoDelay(true);
        WiFi.setSleep(false);
        _listening = true;
        _nextMdnsMs = 0;
    } else if (!up && _listening) {
        for (Peer& peer : _peers) {
            if (peer.used && isWifi(peer.conn)) {
                dropPeer(peer);
                peer = Peer();
            }
        }
        _tcpServer.end();
        _listening = false;
        _openAdvertised = -1;
        changed(Redraw);
    }
    if (!_listening) return;

    // The name service is lost whenever the Wi-Fi code restarts it, so look now and then.
    const int8_t open = _tracker.linkScreenOpen() ? 1 : 0;
    if (static_cast<int32_t>(now - _nextMdnsMs) >= 0 || open != _openAdvertised) {
        _nextMdnsMs = now + MDNS_EVERY_MS;
        esp_wifi_set_ps(WIFI_PS_NONE);  // a dozing radio answers other boards late
        keepPathOpen();
        // Setting a detail tells whether the service is there: it is lost whenever the
        // Wi-Fi code restarts the name service, and then it is added again.
        char id[8];
        snprintf(id, sizeof(id), "%04X", _status.myId);
        esp_err_t err = mdns_service_txt_item_set("_mtglife", "_tcp", "open", open ? "1" : "0");
        if (err != ESP_OK) {
            const bool added = MDNS.addService("mtglife", "tcp", PORT);
            Serial.printf("Wi-Fi table: service added %d\n", added);
            if (!added) return;
            err = mdns_service_txt_item_set("_mtglife", "_tcp", "open", open ? "1" : "0");
        }
        mdns_service_txt_item_set("_mtglife", "_tcp", "id", id);
        _openAdvertised = err == ESP_OK ? open : -1;
    }

    WiFiClient fresh = _tcpServer.accept();
    if (fresh) {
        int slot = -1;
        for (int i = 0; i < ui::MAX_LINKED && slot < 0; i++) {
            if (!_peers[i].used) slot = i;
        }
        if (slot < 0) {
            fresh.stop();
        } else {
            fresh.setNoDelay(true);
            _tcp[slot] = fresh;
            Peer& peer = _peers[slot];
            peer = Peer();
            peer.used = true;
            peer.conn = WIFI_CONN + slot;
            peer.dropAtMs = now + HELLO_WAIT_MS;
            peer.heardMs = now;
        }
    }
    for (int i = 0; i < ui::MAX_LINKED; i++) {
        Peer& peer = _peers[i];
        if (!peer.used || !isWifi(peer.conn)) continue;
        Event e{};
        e.type = Event::Written;
        e.conn = peer.conn;
        size_t size = 0;
        while (readFrame(_tcp[i], peer.rx, peer.rxSize, e.data, size)) {
            e.size = size;
            peer.heardMs = now;
            hostEvent(e);
            if (!peer.used) break;
        }
        // A board that says nothing for a while is gone. Boards repeat their hello for this.
        if (peer.used && peer.accepted && static_cast<int32_t>(now - peer.heardMs) > static_cast<int32_t>(HOST_SILENT_MS)) {
            _tcp[i].stop();
            peer = Peer();
            changed(Redraw);
        }
    }
}

// Client: the Wi-Fi worker finds hosts; this connects and listens.
void Link::connectTcp(const Event& found) {
    NimBLEDevice::getScan()->stop();
    WiFi.setSleep(false);  // a sleeping radio makes the first packets slow
    dropTcp();
    const bool reached = _tcpClient.connect(IPAddress(found.ip), PORT, TCP_CONNECT_MS);
    if (reached) {
        _tcpClient.setNoDelay(true);
        uint8_t hello[wire::HELLO_SIZE];
        wire::encodeHello(hello, _status.myId);
        if (writeFrame(_tcpClient, hello, sizeof(hello))) {
            _viaWifi = true;
            _lastHeardMs = millis();
            if (_toHost) {  // moved over from Bluetooth
                _toHost = nullptr;
                if (_client && _client->isConnected()) _client->disconnect();
            }
            return;
        }
        _tcpClient.stop();
    }
    _retryAtMs = millis() + (linked() ? 5000 : 1500);
    if (!linked()) startScan();
}

void Link::wifiClientTick(uint32_t now) {
    // The worker only looks while there is something to find.
    _discover = wifiUp() && (!linked() || (!_viaWifi && _status.role == ui::LinkStatus::Client)) &&
                (_status.role == ui::LinkStatus::Searching ||
                 (_status.role == ui::LinkStatus::Client &&
                  static_cast<int32_t>(now - _retryAtMs) >= 0));
    // A dozing radio answers other boards late, so stay awake while looking for a table.
    static uint32_t awakeMs = 0;
    if (_discover && now - awakeMs > 3000) {
        awakeMs = now;
        esp_wifi_set_ps(WIFI_PS_NONE);
        keepPathOpen();
    }
    if (!_viaWifi) return;
    // Tell the host this board is still here.
    static uint32_t keepAliveMs = 0;
    if (now - keepAliveMs > HEARTBEAT_MS) {
        keepAliveMs = now;
        uint8_t hello[wire::HELLO_SIZE];
        wire::encodeHello(hello, _status.myId);
        writeFrame(_tcpClient, hello, sizeof(hello));
    }
    Event e{};
    e.type = Event::Notified;
    size_t size = 0;
    while (readFrame(_tcpClient, _clientRx, _clientRxSize, e.data, size)) {
        e.size = size;
        clientEvent(e);
        if (!_viaWifi) return;
    }
}

// Asks the network for tables. A search takes seconds, so it runs on its own task.
void Link::discoverTask(void* self) {
    Link* link = static_cast<Link*>(self);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (!link->_discover) continue;
        const int n = MDNS.queryService("mtglife", "tcp");
        for (int i = 0; i < n && link->_discover; i++) {
            Event e{};
            e.type = Event::Found;
            e.wifi = true;
            e.open = MDNS.txt(i, "open") == "1";
            e.tableId = static_cast<uint16_t>(strtoul(MDNS.txt(i, "id").c_str(), nullptr, 16));
            e.ip = static_cast<uint32_t>(MDNS.address(i));
            if (e.tableId && uxQueueSpacesAvailable(link->_queue) > 8) {
                xQueueSend(link->_queue, &e, 0);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

// ---------------------------------------------------------------- gateway

// Without Wi-Fi, now and then listen for a few seconds for a gateway.
void Link::gatewayTick(uint32_t now) {
    if (!_home || !_status.available || !_gwHasKey) return;
    const ui::HomeNetwork::State state = _home->homeState();
    if (state == ui::HomeNetwork::Connecting) return;
    // On Wi-Fi already, only look to learn whether a gateway is here, and only once.
    if (state == ui::HomeNetwork::Connected && _gwSsid[0]) return;
    if (_status.role == ui::LinkStatus::Client || _status.role == ui::LinkStatus::Searching) return;
    if (static_cast<int32_t>(now - _nextGatewayMs) < 0) return;
    _nextGatewayMs = now + (state == ui::HomeNetwork::Connected ? GATEWAY_ONLINE_MS : GATEWAY_EVERY_MS);
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (scan->isScanning()) return;
    scan->setScanCallbacks(this, true);
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(60);
    scan->setMaxResults(0);
    const bool ok = scan->start(GATEWAY_LOOK_MS, false, true);
    Serial.printf("Gateway: looking (%d), wifi state %d\n", ok, static_cast<int>(state));
}

// Reads the home Wi-Fi login from a gateway (sealed with its key) and joins it.
void Link::fetchLogin(const Event& gateway) {
    if (!_home || _home->homeState() == ui::HomeNetwork::Connecting) return;
    if (!_gwHasKey) return;  // without the key a login can't be read, so don't even connect
    if (wifiUp() && _gwSsid[0]) return;
    if (static_cast<int32_t>(millis() - _nextFetchMs) < 0) return;
    char name[sizeof(_gwName)] = "";
    memcpy(name, gateway.data, std::min<size_t>(gateway.size, sizeof(name) - 1));
    _nextFetchMs = millis() + GATEWAY_RETRY_MS;
    NimBLEDevice::getScan()->stop();
    if (!_gwClient) {
        _gwClient = NimBLEDevice::createClient();
        _gwClient->setConnectTimeout(CONNECT_TIMEOUT_MS);
    }
    bool joined = false;
    if (_gwClient->connect(NimBLEAddress(gateway.address))) {
        NimBLERemoteService* service = _gwClient->getService(GATEWAY_UUID);
        NimBLERemoteCharacteristic* login =
            service ? service->getCharacteristic(LOGIN_UUID) : nullptr;
        if (login) {
            const NimBLEAttValue value = login->readValue();
            // Sealed with the gateway's key: anything that doesn't open with ours is ignored.
            uint8_t text[200];
            const int size = value.size() > sizeof(text) + gwcrypto::OVERHEAD
                                 ? -1
                                 : gwcrypto::open(_gwSecret, value.data(), value.size(), text);
            if (size < 0 && value.size()) {
                if (_status.gatewayKey != 2) changed(Redraw);
                _status.gatewayKey = 2;
            }
            JsonDocument doc;
            if (size > 0 && !deserializeJson(doc, text, size) && doc["s"].is<const char*>()) {
                if (_status.gatewayKey != 1) changed(Redraw);
                _status.gatewayKey = 1;
                const char* ssid = doc["s"].as<const char*>();
                if (wifiUp()) {
                    // Already online: just learn whether this is the gateway's network.
                    if (_home->homeName() == ssid) rememberGateway(name, ssid);
                } else if (_home->joinHome(ssid, doc["p"] | "")) {
                    joined = true;
                    rememberGateway(name, ssid);
                }
            }
        }
    }
    if (_gwClient->isConnected()) _gwClient->disconnect();
    Serial.println(joined ? "Gateway: joining its network" : "Gateway: no login received");
    if (_status.role == ui::LinkStatus::Client || _status.role == ui::LinkStatus::Searching) startScan();
}

bool Link::setGatewayKey(const char* typed) {
    char key[gwcrypto::KEY_CHARS + 1];
    if (!typed || !*typed) {
        _gwHasKey = false;
        _prefs.putString("gwkey", "");
    } else {
        if (!gwcrypto::normalize(typed, key) || !gwcrypto::derive(key, _gwSecret)) return false;
        _gwHasKey = true;
        _prefs.putString("gwkey", key);
    }
    _status.gatewayKey = _gwHasKey ? 1 : 0;
    _nextFetchMs = 0;  // try a gateway straight away
    _nextGatewayMs = 0;
    changed(Redraw);
    return true;
}

void Link::rememberGateway(const char* name, const char* ssid) {
    snprintf(_gwName, sizeof(_gwName), "%s", name[0] ? name : "Gateway");
    snprintf(_gwSsid, sizeof(_gwSsid), "%s", ssid);
    _prefs.putString("gwname", _gwName);
    _prefs.putString("gwssid", _gwSsid);
    _nextStatusMs = 0;
}

// What the screens show about Wi-Fi and the gateway.
void Link::refreshStatus(uint32_t now) {
    if (static_cast<int32_t>(now - _nextStatusMs) < 0) return;
    _nextStatusMs = now + 1000;
    const bool up = wifiUp();
    const String name = up ? _home->homeName() : String("");
    const bool onGateway = up && _gwSsid[0] && name == _gwSsid;
    int wifiBoards = 0;
    for (const Peer& peer : _peers) wifiBoards += peer.used && peer.accepted && isWifi(peer.conn);
    const bool same = up == _status.wifi && name == _status.wifiName &&
                      onGateway == (_status.gateway[0] != 0) && _viaWifi == _status.viaWifi &&
                      wifiBoards == _status.wifiBoards;
    if (same) return;
    _status.wifi = up;
    snprintf(_status.wifiName, sizeof(_status.wifiName), "%s", name.c_str());
    snprintf(_status.gateway, sizeof(_status.gateway), "%s", onGateway ? _gwName : "");
    _status.viaWifi = _viaWifi;
    _status.wifiBoards = wifiBoards;
    changed(Redraw);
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
