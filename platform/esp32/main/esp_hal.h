// app::Hal for the ESP32: the board (or the simulated board in QEMU) plus the system services:
// clock, settings store (NVS partition "store"), firmware update with rollback, network, system info.
#pragma once
#include <string>

#include "app/hal.h"
#include "board.h"
#include "esp_ota_ops.h"
#include "network.h"
#include "nvs.h"

namespace dob::esp32 {

class EspHal : public app::Hal {
 public:
  EspHal(Board& board, Network& net) : board_(board), net_(net) {}
  // Opens the settings store. Returns false if the partition could not be used (then nothing persists).
  bool beginStore(std::string& err);

  int64_t monoUs() override;

  void stepperSetRate(int ch, double stepsPerSec) override { board_.stepperSetRate(ch, stepsPerSec); }
  int64_t stepperPosition(int ch) override { return board_.stepperPosition(ch); }
  void motorsEnable(bool on) override { board_.motorsEnable(on); }
  void tmcWrite(const uint8_t* datagram, int len) override { board_.tmcWrite(datagram, len); }
  bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) override {
    return board_.encoderTransfer(idx, tx, rx, len);
  }
  int switchInput(int idx) override { return board_.switchInput(idx); }
  float adcVolts(int ch) override { return board_.adcVolts(ch); }
  int am2302Read(uint8_t* levels, uint16_t* durUs, int max) override { return board_.am2302Read(levels, durUs, max); }
  void pwmSet(int ch, float duty) override { board_.pwmSet(ch, duty); }
  void pwmFrequency(int ch, float hz) override { board_.pwmFrequency(ch, hz); }
  void ledsShow(const uint8_t* grb, int count) override { board_.ledsShow(grb, count); }

  bool storeGet(const char* key, std::string& out) override;
  bool storeSet(const char* key, const std::string& value) override;
  bool storeErase(const char* key) override;
  void storeEraseAll() override;

  bool otaBegin(size_t totalSize, std::string& err) override;
  bool otaWrite(const uint8_t* data, size_t len, std::string& err) override;
  bool otaEnd(std::string& err) override;
  void otaAbort() override;
  void otaMarkValid() override;
  void reboot() override;

  void wifiApply(const app::WifiConfig& cfg) override { net_.apply(cfg); }
  app::WifiStatus wifiStatus() override { return net_.status(); }
  std::vector<app::WifiNetwork> wifiScan(bool start, bool& scanning) override { return net_.scan(start, scanning); }
  bool ntpTime(int64_t& unixUs) override { return net_.ntpTime(unixUs); }

  app::SysInfo sysInfo() override;

  // Checks the start of an uploaded image (exposed for tests): ESP32 app image of this project.
  static bool checkImageStart(const uint8_t* d, size_t n, const char* project, std::string& err);

 private:
  Board& board_;
  Network& net_;
  nvs_handle_t nvs_ = 0;
  bool nvsOk_ = false;
  // Firmware update in progress.
  esp_ota_handle_t ota_ = 0;
  const esp_partition_t* otaPart_ = nullptr;
  bool otaOpen_ = false, otaChecked_ = false;
  size_t otaTotal_ = 0, otaBytes_ = 0;
  std::string otaHead_;
};

}  // namespace dob::esp32
