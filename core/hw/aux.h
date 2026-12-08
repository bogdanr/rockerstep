// Thermal (mirror fan, dew heater), power (battery gauge) and LED radar logic.
#pragma once
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>

namespace dob::hw {

// ---------------- Thermal ----------------
enum class AutoMode : uint8_t { Off = 0, On, Auto };
const char* autoModeName(AutoMode m);
AutoMode autoModeFrom(const std::string& s, AutoMode def);

struct ThermalConfig {
  AutoMode fanMode = AutoMode::Auto;
  float fanHigh = 1.0f;          // duty when cooling hard
  float fanQuiet = 0.5f;         // duty near equilibrium
  bool fanOnOff = false;         // fan behind a DC converter: no PWM, quiet level = full on
  double deltaHigh = 1.0;        // mirror - air above this: full speed (C)
  double deltaOff = 0.3;         // below this: off
  double noSensorMinutes = 60;   // auto mode without a mirror sensor: run this long after power-up
  AutoMode heaterMode = AutoMode::Auto;
  float heaterManual = 0.3f;     // duty in On mode
  float heaterMax = 0.5f;        // safety cap (e.g. 0.36 for a 12 V heater on 20 V)
  double spreadStart = 5.0;      // air - dew point below this: start heating (C)
  double spreadFull = 1.0;       // at or below this: full power
};

struct ThermalInputs {
  double nowS = 0;
  double mirrorC = NAN;          // NaN = no sensor
  double airC = NAN;
  double rh = NAN;
  bool fanPaused = false;
  bool powerCritical = false;
};

struct ThermalState {
  float fan = 0, heater = 0;     // duties 0..1
  double delta = NAN;            // mirror - air
  double dewC = NAN;
  double spread = NAN;           // air - dew point
  bool dewRisk = false;
  double coolEtaMin = NAN;       // minutes until mirror - air < 0.5 C
  std::string fanReason;
};

class ThermalController {
 public:
  void configure(const ThermalConfig& c) { cfg_ = c; }
  const ThermalConfig& config() const { return cfg_; }
  ThermalState update(const ThermalInputs& in);

 private:
  ThermalConfig cfg_;
  bool fanOn_ = false;
  bool fanHigh_ = false;
  std::deque<std::pair<double, double>> hist_;  // (time s, delta) every 30 s
  double lastHistS_ = -1e9;
};

// ---------------- Power ----------------
enum class BatteryType : uint8_t { Makita18 = 0, Pd20, LeadAcid12, LiFePO4_12, Custom };
const char* batteryTypeName(BatteryType t);
BatteryType batteryTypeFrom(const std::string& s);

struct PowerConfig {
  BatteryType type = BatteryType::Makita18;
  double customEmpty = 15.0, customFull = 21.0;  // volts
};

struct PowerState {
  bool present = false;     // a divider is fitted and reads sensibly
  double volts = NAN;
  int percent = -1;         // -1 unknown (e.g. USB-PD supply)
  double etaMin = NAN;      // minutes left at the recent rate
  int level = 0;            // 0 ok, 1 low, 2 critical
  std::string source;       // "battery", "usb-pd", "usb", "unknown"
};

class PowerMonitor {
 public:
  void configure(const PowerConfig& c) { cfg_ = c; }
  PowerState update(double volts, double nowS);

 private:
  PowerConfig cfg_;
  double filt_ = NAN;
  std::deque<std::pair<double, double>> hist_;  // (time s, percent) every 60 s
  double lastHistS_ = -1e9;
  int level_ = 0;
};
int liIonPercent(double cellVolts);

// ---------------- LED radar ----------------
struct LedConfig {
  int rotation = 0;          // 0, 90, 180, 270 degrees
  bool flipX = false;
  bool flipY = false;
  bool serpentine = false;   // row order of the matrix wiring
  uint8_t brightness = 6;    // red level for the target dot (1..255)
  int trayCount = 0;         // extra LEDs after the matrix (eyepiece tray light)
  uint8_t trayLevel = 0;     // 0 = off
};

struct RadarInput {
  bool show = false;         // radar requested and a target exists
  double dAz = 0;            // degrees to move in azimuth (encoder frame), signed
  double dAlt = 0;           // degrees to move in altitude, signed
  double alt = 45;           // current altitude, degrees (scales azimuth)
  double dist = 0;           // great-circle distance, degrees
  double fieldRadius = 0.25; // degrees
  uint32_t nowMs = 0;
  bool test = false;         // test pattern
};

constexpr int kMatrixLeds = 64;
// Fills `grb` with (64 + trayCount) * 3 bytes. Returns the number of LEDs.
int renderRadar(const RadarInput& in, const LedConfig& cfg, uint8_t* grb, int maxLeds);
// Maps matrix (x, y), x to the right and y down, to the LED index.
int ledIndex(int x, int y, const LedConfig& cfg);

}  // namespace dob::hw
