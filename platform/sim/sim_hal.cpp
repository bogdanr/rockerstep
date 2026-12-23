#include "sim_hal.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "hw/devices.h"
#include "util/json.h"

namespace dob::sim {

SimHal::SimHal(SimWorld& world, const int64_t* manualClock) : world_(world), manual_(manualClock) {
  start_ = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int64_t SimHal::monoUs() {
  if (manual_) return *manual_;
  int64_t t = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  return t - start_ + 1000000;
}

void SimHal::advance(double dt) {
  std::lock_guard<std::mutex> lk(mu_);
  world_.advance(dt);
  // Mirror cools toward the air: time constant 60 min still air, 20 min with the fan at full speed.
  double tau = 3600.0 / (1.0 + 2.0 * pwm_[0]);
  world_.mirrorC += (world_.airC - world_.mirrorC) * (dt / tau);
}

void SimHal::stepperSetRate(int ch, double r) {
  if (ch < 0 || ch > 1) return;
  std::lock_guard<std::mutex> lk(mu_);
  world_.setStepRate(ch, r);
}

int64_t SimHal::stepperPosition(int ch) {
  if (ch < 0 || ch > 1) return 0;
  std::lock_guard<std::mutex> lk(mu_);
  return world_.stepPosition(ch);
}

void SimHal::motorsEnable(bool on) {
  std::lock_guard<std::mutex> lk(mu_);
  world_.motorsEnabled = on;
}

void SimHal::tmcWrite(const uint8_t* d, int len) {
  uint8_t addr, reg;
  uint32_t v;
  if (len != 8 || !hw::tmc2209::parseWrite(d, addr, reg, v)) {
    tmcBad_++;
    return;
  }
  std::lock_guard<std::mutex> lk(mu_);
  tmc_[addr][reg] = v;
  tmcWrites_++;
}

bool SimHal::encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) {
  if (idx < 0 || idx > 1 || len != 6 || tx[0] != 0xA0 || tx[1] != 0x03) return false;
  std::lock_guard<std::mutex> lk(mu_);
  world_.encoderFrame(idx, rx);
  return true;
}

int SimHal::switchInput(int idx) { return (idx >= 0 && idx < 2) ? switchLevel[idx] : -1; }

float SimHal::adcVolts(int ch) {
  std::lock_guard<std::mutex> lk(mu_);
  if (ch == 0) {
    hw::NtcConfig c;
    if (!world_.ntcPresent) return static_cast<float>(c.vRef * c.rParallel / (c.rParallel + c.rPullup));
    return static_cast<float>(hw::ntcVolts(c, world_.mirrorC));
  }
  if (ch == 1) {
    hw::DividerConfig c;
    if (!world_.dividerPresent) return 3.2f;
    return static_cast<float>(hw::dividerPinVolts(c, world_.batteryV));
  }
  return NAN;
}

int SimHal::am2302Read(uint8_t* levels, uint16_t* durUs, int max) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!world_.am2302Present) return 0;
  return hw::am2302::encode(world_.humidity, world_.airC, levels, durUs, max);
}

void SimHal::pwmSet(int ch, float duty) {
  if (ch < 0 || ch > 1) return;
  std::lock_guard<std::mutex> lk(mu_);
  pwm_[ch] = duty;
}

void SimHal::pwmFrequency(int, float) {}

void SimHal::ledsShow(const uint8_t* grb, int count) {
  std::lock_guard<std::mutex> lk(mu_);
  leds_.assign(grb, grb + count * 3);
}

std::vector<uint8_t> SimHal::leds() const {
  std::lock_guard<std::mutex> lk(mu_);
  return leds_;
}

std::map<uint8_t, std::map<uint8_t, uint32_t>> SimHal::tmcRegisters() const {
  std::lock_guard<std::mutex> lk(mu_);
  return tmc_;
}

void SimHal::setStoreFile(const std::string& path) {
  std::lock_guard<std::mutex> lk(mu_);
  storePath_ = path;
  std::ifstream f(path);
  if (!f) return;
  std::stringstream ss;
  ss << f.rdbuf();
  json::Value j = json::Value::parse(ss.str());
  for (const auto& kv : j.items()) store_[kv.first] = kv.second.asStr();
}

void SimHal::saveFile() {
  if (storePath_.empty()) return;
  json::Value j = json::Value::object();
  for (const auto& kv : store_) j.set(kv.first, kv.second);
  std::ofstream f(storePath_ + ".tmp");
  f << j.dump();
  f.close();
  std::rename((storePath_ + ".tmp").c_str(), storePath_.c_str());
}

bool SimHal::storeGet(const char* key, std::string& out) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = store_.find(key);
  if (it == store_.end()) return false;
  out = it->second;
  return true;
}

bool SimHal::storeSet(const char* key, const std::string& value) {
  if (std::string(key).size() > 15) return false;  // same limit as NVS
  std::lock_guard<std::mutex> lk(mu_);
  store_[key] = value;
  saveFile();
  return true;
}

bool SimHal::storeErase(const char* key) {
  std::lock_guard<std::mutex> lk(mu_);
  store_.erase(key);
  saveFile();
  return true;
}

void SimHal::storeEraseAll() {
  std::lock_guard<std::mutex> lk(mu_);
  store_.clear();
  saveFile();
}

bool SimHal::otaBegin(size_t total, std::string& err) {
  if (total < 1024 || total > 0x400000) {
    err = "image size not plausible";
    return false;
  }
  otaOpen_ = true;
  otaExpected_ = total;
  otaBytes_ = 0;
  return true;
}

bool SimHal::otaWrite(const uint8_t* data, size_t len, std::string& err) {
  if (!otaOpen_) {
    err = "not open";
    return false;
  }
  if (otaBytes_ == 0 && len > 0 && data[0] != 0xE9) {
    err = "not an ESP32 firmware image";
    otaOpen_ = false;
    return false;
  }
  otaBytes_ += len;
  if (otaBytes_ > otaExpected_) {
    err = "more data than announced";
    otaOpen_ = false;
    return false;
  }
  return true;
}

bool SimHal::otaEnd(std::string& err) {
  if (!otaOpen_ || otaBytes_ != otaExpected_) {
    err = "incomplete image";
    otaOpen_ = false;
    return false;
  }
  otaOpen_ = false;
  return true;
}

void SimHal::otaAbort() { otaOpen_ = false; }
void SimHal::otaMarkValid() {}
void SimHal::reboot() { rebootRequested_ = true; }

void SimHal::wifiApply(const app::WifiConfig& cfg) {
  std::lock_guard<std::mutex> lk(mu_);
  wifi_ = cfg;
}

app::WifiStatus SimHal::wifiStatus() {
  std::lock_guard<std::mutex> lk(mu_);
  app::WifiStatus s;
  s.mode = "host";
  s.apOn = true;
  s.apSsid = wifi_.apSsid;
  s.apIp = "127.0.0.1";
  s.apClients = 1;
  s.staConnected = !wifi_.sta.empty() && wifi_.sta[0].pass != "wrong";  // a password that never works
  if (s.staConnected) {
    s.staSsid = wifi_.sta[0].ssid;
    s.staIp = "127.0.0.1";
    s.staRssi = -55;
  }
  return s;
}

std::vector<app::WifiNetwork> SimHal::wifiScan(bool start, bool& scanning) {
  int64_t now = monoUs();
  std::lock_guard<std::mutex> lk(mu_);
  if (scanStartUs_ >= 0 && now - scanStartUs_ >= 1500000) {
    scanStartUs_ = -1;
    scanned_ = true;
  }
  if (start && scanStartUs_ < 0) scanStartUs_ = now;
  scanning = scanStartUs_ >= 0;
  if (!scanned_) return {};
  return {{"HomeNetwork", -48, true}, {"Neighbour", -77, true}, {"Cafe guest", -85, false}};
}

bool SimHal::ntpTime(int64_t& unixUs) {
  if (!ntpAvailable) return false;
  unixUs = ntpUtcAtStartUs + monoUs();
  return true;
}

app::SysInfo SimHal::sysInfo() {
  app::SysInfo s;
  s.fwVersion = app::kFirmwareVersion;
  s.buildDate = __DATE__ " " __TIME__;
  s.chip = "simulator";
  s.resetReason = "power-on";
  s.idfVersion = "n/a";
  s.heapFree = 180000;
  s.heapMin = 150000;
  s.heapLargest = 110000;
  s.uptimeUs = monoUs();
  s.mac = "00001A2B";
  s.simulator = true;
  s.partition = "sim";
  return s;
}

SimRunner::SimRunner(uint32_t seed) : world(seed), hal(world, &now), app(hal) {
  hal.ntpAvailable = false;
  app.begin();
}

void SimRunner::run(double seconds) {
  int64_t end = now + static_cast<int64_t>(seconds * 1e6);
  while (now < end) {
    now += 2000;
    ticks_++;
    hal.advance(0.002);
    app.motionTick();
    if (ticks_ % 25 == 0) app.plannerTick();
    if (ticks_ % 50 == 0) app.auxTick();
  }
}

}  // namespace dob::sim
