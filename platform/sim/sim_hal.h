// Hal implementation backed by the simulated telescope, plus a single-threaded runner for tests.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "app/hal.h"
#include "sim_world.h"

namespace dob::sim {

class SimHal : public app::Hal {
 public:
  // clock == nullptr: real steady clock. Otherwise a manual clock (tests).
  explicit SimHal(SimWorld& world, const int64_t* manualClock = nullptr);

  // Optional file for persistence (simulator binary); empty = memory only.
  void setStoreFile(const std::string& path);

  int64_t monoUs() override;
  void stepperSetRate(int ch, double stepsPerSec) override;
  int64_t stepperPosition(int ch) override;
  void motorsEnable(bool on) override;
  void tmcWrite(const uint8_t* datagram, int len) override;
  bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) override;
  int switchInput(int idx) override;
  float adcVolts(int ch) override;
  int am2302Read(uint8_t* levels, uint16_t* durUs, int max) override;
  void pwmSet(int ch, float duty) override;
  void pwmFrequency(int ch, float hz) override;
  void ledsShow(const uint8_t* grb, int count) override;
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
  void wifiApply(const app::WifiConfig& cfg) override;
  app::WifiStatus wifiStatus() override;
  std::vector<app::WifiNetwork> wifiScan(bool start, bool& scanning) override;
  bool ntpTime(int64_t& unixUs) override;
  app::SysInfo sysInfo() override;

  // Simulation control (thread-safe).
  std::mutex& worldMutex() { return mu_; }
  void advance(double dt);  // moves the world (motion thread)
  float fanDuty() const { return pwm_[0]; }
  float heaterDuty() const { return pwm_[1]; }
  std::vector<uint8_t> leds() const;
  std::map<uint8_t, std::map<uint8_t, uint32_t>> tmcRegisters() const;  // address -> reg -> value
  int tmcWrites() const { return tmcWrites_; }
  int tmcBadFrames() const { return tmcBad_; }
  bool rebootRequested() const { return rebootRequested_; }
  size_t otaBytes() const { return otaBytes_; }
  bool motorsEnabled() const { return world_.motorsEnabled; }
  int switchLevel[2] = {0, 0};
  bool ntpAvailable = false;
  int64_t ntpUtcAtStartUs = 0;

 private:
  void saveFile();
  SimWorld& world_;
  const int64_t* manual_;
  int64_t start_;
  mutable std::mutex mu_;
  std::map<std::string, std::string> store_;
  std::string storePath_;
  float pwm_[2] = {0, 0};
  std::vector<uint8_t> leds_;
  std::map<uint8_t, std::map<uint8_t, uint32_t>> tmc_;
  std::atomic<int> tmcWrites_{0}, tmcBad_{0};
  bool rebootRequested_ = false;
  bool otaOpen_ = false;
  size_t otaExpected_ = 0, otaBytes_ = 0;
  app::WifiConfig wifi_;
  int64_t scanStartUs_ = -1;
  bool scanned_ = false;
};

// Runs the app with a manual clock: motion 500 Hz, planner 20 Hz, aux 10 Hz.
class SimRunner {
 public:
  explicit SimRunner(uint32_t seed = 1);
  void run(double seconds);
  int64_t now = 1000000;
  SimWorld world;
  SimHal hal;
  app::App app;

 private:
  int64_t ticks_ = 0;
};

}  // namespace dob::sim
