// Hardware abstraction implemented by platform/esp32 (the real board) and platform/sim (the simulator).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dob::app {

struct WifiConfig {
  std::string apSsid, apPass;
  int apChannel = 6;
  bool apAlways = true;
  struct Net {
    std::string ssid, pass;
  };
  std::vector<Net> sta;
  std::string hostname = "rockerstep";
};

struct WifiStatus {
  bool apOn = false;
  std::string apSsid;
  std::string apIp;
  int apClients = 0;
  bool staConnected = false;
  std::string staSsid;
  std::string staIp;
  int staRssi = 0;
  std::string mode;  // "ap", "sta", "ap+sta", "eth" (QEMU), "host" (simulator)
};

struct WifiNetwork {
  std::string ssid;
  int rssi = 0;
  bool secure = true;
};

struct SysInfo {
  std::string fwVersion, buildDate, chip, resetReason, idfVersion;
  uint32_t heapFree = 0, heapMin = 0, heapLargest = 0;
  int64_t uptimeUs = 0;
  std::string mac;  // last 4 hex digits are used for the hotspot name
  bool simulator = false;
  bool otaPendingVerify = false;   // running a new firmware that has not confirmed itself yet
  std::string partition;           // firmware slot running now ("ota_0" / "ota_1")
};

class Hal {
 public:
  virtual ~Hal() = default;
  virtual int64_t monoUs() = 0;

  // Steppers 0 = az, 1 = alt, 2 = Z (spare), 3 = E0 (spare).
  virtual void stepperSetRate(int ch, double stepsPerSec) = 0;
  virtual int64_t stepperPosition(int ch) = 0;
  virtual void motorsEnable(bool on) = 0;
  virtual void tmcWrite(const uint8_t* datagram, int len) = 0;

  // Encoders 0 = az, 1 = alt: one SPI transaction.
  virtual bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) = 0;

  // Drive switches 0/1 on X-MIN / Y-MIN: returns the input level (0/1).
  virtual int switchInput(int idx) = 0;
  // ADC: 0 = mirror thermistor (TE), 1 = battery divider (TB). Volts, NaN on error.
  virtual float adcVolts(int ch) = 0;
  // AM2302 transaction: fills line levels and durations (us). Returns the count, or -1.
  virtual int am2302Read(uint8_t* levels, uint16_t* durUs, int max) = 0;
  // PWM outputs: 0 = fan, 1 = heater. Duty 0..1.
  virtual void pwmSet(int ch, float duty) = 0;
  virtual void pwmFrequency(int ch, float hz) = 0;
  // WS2812 chain on the fan output; grb has count * 3 bytes.
  virtual void ledsShow(const uint8_t* grb, int count) = 0;

  // Small persistent blobs (settings, alignment, user data).
  virtual bool storeGet(const char* key, std::string& out) = 0;
  virtual bool storeSet(const char* key, const std::string& value) = 0;
  virtual bool storeErase(const char* key) = 0;
  virtual void storeEraseAll() = 0;

  // Firmware update.
  virtual bool otaBegin(size_t totalSize, std::string& err) = 0;
  virtual bool otaWrite(const uint8_t* data, size_t len, std::string& err) = 0;
  virtual bool otaEnd(std::string& err) = 0;
  virtual void otaAbort() = 0;
  virtual void otaMarkValid() = 0;
  virtual void reboot() = 0;

  // Network.
  virtual void wifiApply(const WifiConfig& cfg) = 0;
  virtual WifiStatus wifiStatus() = 0;
  // Networks seen by the last scan. With start = true a new scan begins in the background (if none is
  // running); `scanning` tells whether one is in progress. Never blocks: a scan takes ~3 s.
  virtual std::vector<WifiNetwork> wifiScan(bool start, bool& scanning) = 0;
  // NTP: returns true and the UTC time once synchronised (home WiFi only).
  virtual bool ntpTime(int64_t& unixUs) = 0;

  virtual SysInfo sysInfo() = 0;
};

}  // namespace dob::app
