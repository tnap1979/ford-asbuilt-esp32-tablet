#include "links.h"
#include "../esp_common/twai_bus.h"
#include "board.h"
#include "bridge.h"
#include "fake_ecu.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Network.h>
#include <WiFi.h>
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"

static LinkKind s_kind = LinkKind::None;
static IUdsTransport* s_transport = nullptr;

// ---------------------------------------------------------------- direct CAN --
static TwaiBus s_twai;
static IsoTpUds s_directUds(s_twai);

// ---------------------------------------------------------------- WiFi dongle --
class WifiStream : public IByteStream {
 public:
  WiFiClient client;
  bool write(const uint8_t* d, size_t n) override { return client.connected() && client.write(d, n) == n; }
  int read(uint8_t* d, size_t cap, uint32_t timeoutMs) override {
    uint32_t start = millis();
    while (!client.available()) {
      if (!client.connected()) return -1;
      if (millis() - start >= timeoutMs) return 0;
      delay(2);
    }
    return client.read(d, cap);
  }
};
static WifiStream s_wifi;
static BridgeClient s_wifiBridge(s_wifi);

// ----------------------------------------------------------------- BLE dongle --
class BleStream : public IByteStream {
 public:
  NimBLEClient* client = nullptr;
  NimBLERemoteCharacteristic* rx = nullptr;  // we write here
  StreamBufferHandle_t inbox = nullptr;
  bool write(const uint8_t* d, size_t n) override {
    if (!client || !client->isConnected() || !rx) return false;
    size_t chunk = client->getMTU() > 23 ? client->getMTU() - 3 : 20;
    for (size_t off = 0; off < n; off += chunk) {
      size_t len = n - off < chunk ? n - off : chunk;
      if (!rx->writeValue(d + off, len, false)) return false;
    }
    return true;
  }
  int read(uint8_t* d, size_t cap, uint32_t timeoutMs) override {
    if (!client || !client->isConnected()) return -1;
    return (int)xStreamBufferReceive(inbox, d, cap, pdMS_TO_TICKS(timeoutMs > 200 ? 200 : timeoutMs));
  }
};
static BleStream s_ble;
static BridgeClient s_bleBridge(s_ble);
static bool s_bleInit = false;

void link_ble_release() {
  // Bluetooth and WiFi share one radio: with the BLE controller up, WiFi gets only part of the
  // airtime and big HTTPS downloads stall. Its heap also goes back to WiFi/TLS.
  if (!s_bleInit) return;
  if (s_ble.client && s_ble.client->isConnected()) s_ble.client->disconnect();
  NimBLEDevice::deinit(true);
  s_ble.client = nullptr;
  s_ble.rx = nullptr;
  s_bleInit = false;
}

static void ble_notify_cb(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  if (s_ble.inbox) xStreamBufferSend(s_ble.inbox, data, len, 0);
}

static bool ble_connect(char* detail, size_t cap) {
  if (!s_bleInit) {
    NimBLEDevice::init(DEV_BLE_NAME);
    NimBLEDevice::setMTU(247);
    s_ble.inbox = xStreamBufferCreate(2048, 1);
    s_bleInit = true;
  }
  xStreamBufferReset(s_ble.inbox);
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  NimBLEScanResults found = scan->getResults(6000, false);
  const NimBLEAdvertisedDevice* dev = nullptr;
  NimBLEUUID svc(BRIDGE_BLE_SERVICE);
  for (int i = 0; i < found.getCount(); i++) {
    const NimBLEAdvertisedDevice* d = found.getDevice(i);
    if (d->isAdvertisingService(svc)) { dev = d; break; }
  }
  if (!dev) { snprintf(detail, cap, "No dongle found over Bluetooth. Is it powered?"); return false; }
  if (!s_ble.client) s_ble.client = NimBLEDevice::createClient();
  s_ble.client->setConnectTimeout(8000);
  if (!s_ble.client->connect(dev)) { snprintf(detail, cap, "Bluetooth connection to the dongle failed"); return false; }
  NimBLERemoteService* s = s_ble.client->getService(svc);
  NimBLERemoteCharacteristic* tx = s ? s->getCharacteristic(BRIDGE_BLE_TX_CHAR) : nullptr;
  s_ble.rx = s ? s->getCharacteristic(BRIDGE_BLE_RX_CHAR) : nullptr;
  if (!tx || !s_ble.rx || !tx->subscribe(true, ble_notify_cb)) {
    s_ble.client->disconnect();
    snprintf(detail, cap, "Device is not running the dongle firmware");
    return false;
  }
  return true;
}

// -------------------------------------------------------------- demo vehicle --
static FakeCar* s_car = nullptr;
static IsoTpUds* s_demoUds = nullptr;

// -----------------------------------------------------------------------------
static char s_dongleFw[12] = "";   // "0.45" from the last HELLO
const char* link_dongle_fw() { return s_dongleFw; }

static bool bridge_handshake(BridgeClient& b, uint16_t kbps, const char* via, char* detail, size_t cap) {
  uint8_t info[5];
  if (!b.hello(info, DEV_KIND)) { snprintf(detail, cap, "Dongle did not answer (%s). Firmware mismatch?", via); return false; }
  if (!b.setBitrate(kbps)) { snprintf(detail, cap, "Dongle could not start CAN at %d kbit/s", kbps); return false; }
  snprintf(detail, cap, "Dongle v%d.%d over %s, CAN %d kbit/s", info[1], info[2], via, kbps);
  snprintf(s_dongleFw, sizeof(s_dongleFw), "%d.%02d", info[1], info[2]);
  return true;
}

bool link_wifi_in_use() { return s_kind == LinkKind::WifiDongle; }
IUdsTransport* link_transport() { return s_transport; }

// The active dongle bridge (BLE or WiFi), or nullptr for direct-CAN / demo links.
static BridgeClient* active_bridge() {
  if (s_kind == LinkKind::WifiDongle) return &s_wifiBridge;
  if (s_kind == LinkKind::BleDongle)  return &s_bleBridge;
  return nullptr;
}
bool link_bench_mode(bool on, bool set, bool* result) {
  BridgeClient* b = active_bridge();
  if (!b) return false;
  return b->benchMode(on, set, result);
}

bool link_dongle_batt(uint8_t cmd, BridgeBatt* b) {
  BridgeClient* br = active_bridge();
  return br && b && br->batt(cmd, *b);
}

int link_dongle_fota(uint8_t cmd, char* text, size_t cap) {
  BridgeClient* b = active_bridge();
  if (!b) return -1;
  return b->fota(cmd, text, cap);
}

// Bluetooth link details for the BT info popup.
bool link_ble_info(char* peerAddr, size_t acap, int* rssi, int* mtu) {
  if (s_kind != LinkKind::BleDongle || !s_ble.client || !s_ble.client->isConnected()) return false;
  snprintf(peerAddr, acap, "%s", s_ble.client->getPeerAddress().toString().c_str());
  *rssi = s_ble.client->getRssi();
  *mtu = s_ble.client->getMTU();
  return true;
}

bool link_dongle_status(BridgeStatus* st) {
  BridgeClient* b = active_bridge();
  if (!b || !st) return false;
  return b->status(*st);
}

void link_disconnect() {
  switch (s_kind) {
    case LinkKind::DirectCan: s_twai.end(); break;
    case LinkKind::WifiDongle:
      s_wifi.client.stop();
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      break;
    case LinkKind::BleDongle:
      if (s_ble.client && s_ble.client->isConnected()) s_ble.client->disconnect();
      break;
    default: break;
  }
  s_kind = LinkKind::None;
  s_transport = nullptr;
}

bool link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap) {
  link_disconnect();
  bool ok = false;
  switch (kind) {
    case LinkKind::DirectCan:
      ok = s_twai.begin(CAN_PIN_TX, CAN_PIN_RX, kbps);
      snprintf(detail, cap, ok ? "Built-in CAN at %d kbit/s" : "Could not start the CAN controller (%d kbit/s)", kbps);
      s_transport = &s_directUds;
      break;
    case LinkKind::WifiDongle: {
      WiFi.mode(WIFI_STA);
      WiFi.begin(DONGLE_WIFI_SSID, DONGLE_WIFI_PASS);
      uint32_t start = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) delay(100);
      if (WiFi.status() != WL_CONNECTED) { snprintf(detail, cap, "WiFi network \"%s\" not found. Is the dongle powered?", DONGLE_WIFI_SSID); break; }
      if (!s_wifi.client.connect(DONGLE_IP, BRIDGE_TCP_PORT, 4000)) { snprintf(detail, cap, "Dongle WiFi joined but its service did not answer"); break; }
      s_wifi.client.setNoDelay(true);
      ok = bridge_handshake(s_wifiBridge, kbps, "WiFi", detail, cap);
      s_transport = &s_wifiBridge;
      break;
    }
    case LinkKind::BleDongle:
      ok = ble_connect(detail, cap) && bridge_handshake(s_bleBridge, kbps, "Bluetooth", detail, cap);
      s_transport = &s_bleBridge;
      break;
    case LinkKind::Demo:
      if (!s_car) {
        s_car = new FakeCar();
        s_demoUds = new IsoTpUds(*s_car);
      }
      fake_car_build_demo(*s_car, "3FA6P0VP8HR345192");
      snprintf(detail, cap, "Simulated vehicle - nothing is sent to a real car");
      s_transport = s_demoUds;
      ok = true;
      break;
    default: break;
  }
  if (ok) {
    s_kind = kind;
  } else {
    LinkKind failed = kind;
    s_kind = failed;      // let link_disconnect() release whatever was half-opened
    link_disconnect();
  }
  return ok;
}
