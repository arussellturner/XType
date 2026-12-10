// Simulated BLE HID keyboard host interface for the XType WASM emulator.
#pragma once

#include <cstddef>
#include <cstdint>

namespace freeink {

struct DiscoveredDevice {
  char name[48] = {};
  char addr[18] = {};
  int rssi = -55;
  uint8_t addrType = 0;
  bool hasName = false;
  bool hid = false;
  bool connectable = false;
};

struct PairedDevice {
  char name[48] = {};
  char addr[18] = {};
};

class BleKeyboardHost {
 public:
  bool isRunning() const;
  bool isConnected() const;
  bool isConnecting() const;
  const char* connectedName() const;
  const char* connectedAddr() const;
  bool prioritizeBond(const char* addr);
  uint8_t pairedCount() const;
  const PairedDevice& paired(uint8_t index) const;
  bool forget(const char* addr);
  static constexpr uint8_t kMaxDiscovered = 24;
  bool startScan(uint32_t durationMs = 10000);
  void stopScan();
  bool isScanning() const;
  uint8_t deviceCount() const;
  const DiscoveredDevice& device(uint8_t index) const;
  uint8_t copyDevices(DiscoveredDevice* out, uint8_t maxOut) const;
  void releaseScanResults();
  bool connect(const char* addr);
  bool takePairingPasskey(uint32_t& passkeyOut);
  bool takeConnectFailure(char* out, size_t cap);
};

extern BleKeyboardHost BleHid;

}  // namespace freeink

using freeink::BleHid;
