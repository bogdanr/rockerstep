// Network bring-up behind app::Hal's wifi functions.
//   net_wifi.cpp - the board: own hotspot (always on by default) + home WiFi, mDNS, internet time
//   net_eth.cpp  - QEMU build: emulated OpenCores Ethernet (no WiFi in QEMU)
#pragma once
#include <cstdint>
#include <vector>

#include "app/hal.h"

namespace dob::esp32 {

class Network {
 public:
  virtual ~Network() = default;
  // After esp_netif_init() and the default event loop exist. Does not start the radio yet.
  virtual void begin() = 0;
  // Applies (and on the first call starts) the configuration.
  virtual void apply(const app::WifiConfig& cfg) = 0;
  virtual app::WifiStatus status() = 0;
  // See app::Hal::wifiScan: returns the last results at once; start = begin a background scan.
  virtual std::vector<app::WifiNetwork> scan(bool start, bool& scanning) = 0;
  virtual bool ntpTime(int64_t& unixUs) = 0;
  // Hotspot address answered by the captive-portal DNS (host byte order); 0 = no captive DNS.
  virtual uint32_t captiveIpv4() const = 0;
};

Network* makeNetwork();

}  // namespace dob::esp32
