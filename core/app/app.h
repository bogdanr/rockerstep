// The application: owns the mount, alignment, sensors, thermal and power logic, LEDs, settings and
// persistence. Platform code calls the tick functions from its tasks and passes network requests in.
#pragma once
#include <atomic>
#include <cstdarg>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "../astro/timekeeper.h"
#include "../hw/aux.h"
#include "../hw/devices.h"
#include "../motion/mount.h"
#include "../util/json.h"
#include "alignment.h"
#include "hal.h"
#include "settings.h"

namespace dob::app {

constexpr const char* kFirmwareVersion = "0.2.1";
// RPC client id of the USB port. It says nothing about the web interface being reachable.
constexpr int kUsbClient = -2;
constexpr size_t kUserValueMax = 16384;
// User-data keys: 1-12 characters a-z, 0-9, '_' (NVS keys are limited to 15 characters).
bool validUserKey(const std::string& k);

struct RpcResult {
  bool ok = true;
  json::Value value;
  std::string code;  // error code when !ok
  std::string text;  // plain-words message when !ok
  static RpcResult okv(json::Value v = json::Value::object()) {
    RpcResult r;
    r.value = std::move(v);
    return r;
  }
  static RpcResult err(const std::string& c, const std::string& t) {
    RpcResult r;
    r.ok = false;
    r.code = c;
    r.text = t;
    return r;
  }
};

struct SensorState {
  double mirrorC = NAN, mirrorRawC = NAN;
  double airC = NAN, rh = NAN;
  int64_t airAtUs = 0;
  std::string airError;
  double batteryV = NAN;
  hw::ThermalState thermal;
  hw::PowerState power;
  bool fanPaused = false;
  int64_t fanPauseUntilUs = 0;
};

struct MotorTest {
  bool active = false;
  int axis = 0;
  double rate = 0;         // steps/s
  int64_t steps = 0;       // requested
  int64_t startSteps = 0;
  double startEnc = 0;
  int64_t startUs = 0;
  bool done = false;
  double encDelta = 0;     // rad
  int64_t stepsDelta = 0;
  // Safety: the move stops at once if the encoder leaves [guardMin, guardMax] (altitude safe range) or
  // moves much further than commanded (wrong gear ratio, a runaway).
  bool guard = false;
  double guardMin = 0, guardMax = 0;  // rad, encoder frame
  double expectedRad = 0;             // |commanded| axis motion
  int clientId = -1;
  bool stopRequested = false;
  bool sensor = true;                 // false: no angle sensor, nothing was measured
  std::string stopReason;             // "", "stopped", "limit", "runaway", "encoder", "timeout"
};

// Range capture (setup wizard): the extremes the user moves the axes to by hand.
struct RangeCapture {
  bool active = false;
  bool have = false;
  double min[2] = {0, 0}, max[2] = {0, 0};  // rad, encoder frame (azimuth unwrapped)
};

class App {
 public:
  explicit App(Hal& hal);

  void begin();
  void motionTick();   // ~500 Hz
  void plannerTick();  // ~20 Hz
  void auxTick();      // ~10 Hz

  motion::Mount& mount() { return mount_; }
  Alignment& alignment() { return alignment_; }
  astro::TimeKeeper& time() { return time_; }
  Hal& hal() { return hal_; }
  Settings settings() const;
  bool applySettingsPatch(const json::Value& patch, std::string& warnings);

  // Web UI JSON-RPC. `clientId` identifies the connection (for the joystick deadman).
  RpcResult rpc(const std::string& method, const json::Value& args, int clientId);
  void clientGone(int clientId);
  std::string stateJson();

  // Protocol helpers (LX200, Alpaca, Basic Encoder).
  void setTimeFromClient(int64_t utcUs, astro::TimeSource src);
  void setSiteFromClient(double latDeg, double lonDeg, double elevM, bool haveElev);
  motion::Err syncJ2000(double raJ, double decJ, const std::string& name);
  motion::Err syncApparent(double raApp, double decApp, const std::string& name);
  int64_t utcNow() { return time_.utc(hal_.monoUs()); }

  // Firmware update.
  bool otaBegin(size_t size, std::string& err);
  bool otaWrite(const uint8_t* d, size_t n, std::string& err);
  bool otaEnd(std::string& err);
  void otaAbort();

  // Settings backup (with secrets) and restore.
  std::string exportSettings();
  bool importSettings(const std::string& json, std::string& err);

  void log(const char* fmt, ...);
  std::string logText() const;
  std::string telemetryCsv() const;
  json::Value diagnostics();

  bool rebootRequested() const { return rebootAtUs_ != 0; }

 private:
  void applySettingsLocked();  // pushes settings_ into the mount, encoders, controllers
  motion::MountConfig mountConfigFrom(const Settings& s) const;
  hw::EncoderCalib encoderCalibFrom(const Settings& s, int i) const;
  void writeDrivers(int64_t nowUs, bool force);
  void saveSettingsLocked();
  void markSettingsDirty();
  void persistTick(int64_t nowUs);
  void sensorsTick(int64_t nowUs);
  void ledsTick(int64_t nowUs, const motion::MountSnapshot& snap);
  void switchesTick();
  json::Value axisJson(int i, const motion::MountSnapshot& s) const;
  RpcResult motionResult(motion::Err e);
  bool parseSky(const json::Value& a, double& raJ, double& decJ, std::string& err);

  Hal& hal_;
  astro::TimeKeeper time_;
  motion::Mount mount_;
  Alignment alignment_;

  mutable std::mutex settingsMu_;
  Settings settings_;
  bool settingsDirty_ = false;
  int64_t settingsDirtyAtUs_ = 0;
  int64_t lastAlignSaveUs_ = 0;

  hw::EncoderChannel enc_[2];
  std::atomic<uint32_t> encCalibVersion_{0};
  uint32_t encCalibSeen_ = 0;
  hw::EncoderCalib pendingCalib_[2];
  std::mutex calibMu_;

  mutable std::mutex auxMu_;
  SensorState sensors_;
  hw::ThermalController thermal_;
  hw::PowerMonitor power_;
  int64_t lastNtcUs_ = 0, lastAirUs_ = 0, lastNtpUs_ = 0, lastDriverUs_ = 0;
  bool driversConfigured_ = false;
  bool driverOff_[2] = {false, false};  // freed axes: no motor current
  bool slewCurrent_[2] = {false, false};
  bool driversDirty_ = true;
  int switchCount_[2] = {0, 0};
  int switchState_[2] = {-1, -1};
  double siteTempApplied_ = 1e9;

  std::atomic<bool> radarRequested_{false};
  int64_t radarRequestedAtUs_ = 0;
  int64_t ledTestUntilUs_ = 0;
  std::vector<uint8_t> lastLeds_;
  int64_t lastLedsUs_ = 0;

  std::mutex testMu_;
  MotorTest motorTest_;
  std::atomic<bool> motorTestActive_{false};
  std::mutex rangeMu_;
  RangeCapture range_;
  std::atomic<bool> rangeActive_{false};
  RpcResult startMotorTest(int axis, double deg, double speed, int clientId, int64_t now);

  int jogClient_ = -1;
  int64_t bootUs_ = 0;
  int64_t rebootAtUs_ = 0;
  bool otaActive_ = false;
  size_t otaReceived_ = 0;
  bool markedValid_ = false;
  std::atomic<bool> clientServed_{false};  // the web interface talked to this firmware (OTA confirmation)

  struct TelemetrySample {
    float t;
    float err[2];
    float rate[2];
    float enc[2];
  };
  mutable std::mutex telMu_;
  std::deque<TelemetrySample> telemetry_;
  int64_t lastTelemetryUs_ = 0;

  mutable std::mutex logMu_;
  std::deque<std::string> logLines_;
  int64_t stateSeq_ = 0;
};

}  // namespace dob::app
