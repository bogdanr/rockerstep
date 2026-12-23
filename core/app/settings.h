// Persistent settings. Stored as JSON; every field has a default and a valid range.
// JSON units: degrees, degrees/s, mA (RMS), ohms, volts, percent as 0..1 duties.
#pragma once
#include <string>
#include <vector>

#include "../hw/aux.h"
#include "../hw/devices.h"
#include "../util/json.h"

namespace dob::app {

struct AxisSettings {
  int motorSteps = 200;        // full steps per motor turn (200 = 1.8 deg, 400 = 0.9 deg)
  int microsteps = 32;
  double ratio = 44.4;         // axis turns per motor turn, measured by the setup wizard
  bool motorReverse = false;
  bool encoder = true;         // angle sensor fitted; false = count motor steps
  bool encReverse = false;
  double encZero = 0;          // degrees: raw encoder angle where the axis angle is 0
  double runMa = 800, holdMa = 400, slewMa = 1200;
  double maxSpeed = 10.0;      // deg/s
  double accel = 4.0;          // deg/s^2
  bool limits = false;         // altitude: true
  bool rangeMeasured = false;  // limits come from the wizard's range capture (motor moves need it)
  double limitMin = -5, limitMax = 90;  // degrees (encoder frame)
  bool switchEnabled = false;  // drive-engaged switch on X-MIN / Y-MIN
  bool switchEngagedLow = true;  // switch closed (input low) = drive engaged
  std::vector<double> harmCos, harmSin;  // encoder linearity terms (degrees)
  double stepsPerDeg() const { return motorSteps * microsteps * ratio / 360.0; }
};

struct StaNetwork {
  std::string ssid, pass;
};

struct Eyepiece {
  std::string name;
  double focal = 25;   // mm
  double afov = 68;    // degrees
};

struct Settings {
  // Site
  double lat = 44.43, lon = 26.10, elev = 80;
  std::string siteName = "Bucharest";
  int tzMinutes = 120;  // display only; the phone sends its own offset
  // Axes and drivers
  AxisSettings axis[2];
  double rsense = 0.11;
  bool stealthChop = false;
  // Mount
  double parkAlt = 89;
  bool parkKeepAz = true;
  double parkAz = 0;
  double horizonAlt = 0;
  double guideRate = 0.5;            // x sidereal
  double jog[4] = {4, 16, 240, 0};   // x sidereal; 0 = maximum speed
  // Optics
  double aperture = 406, focal = 1829;
  std::vector<Eyepiece> eyepieces;
  int eyepiece = 0;                  // index of the one in the focuser
  // Network
  std::string apSsid;                // empty = "Rockerstep-XXXX" from the MAC
  std::string apPass = "telescope";
  int apChannel = 6;
  bool apAlways = true;              // keep the hotspot on even when joined to home WiFi
  std::vector<StaNetwork> sta;       // up to 3 home networks
  std::string hostname = "rockerstep";
  // Thermal
  hw::ThermalConfig thermal;
  hw::NtcConfig ntc;
  double mirrorOffset = 0;           // C, added to the mirror sensor
  // Power
  hw::PowerConfig power;
  hw::DividerConfig divider;
  // LEDs
  hw::LedConfig leds;
  std::string radar = "auto";        // off | auto (only when asked) | always
  // Protocols
  bool lx200J2000 = false;           // LX200 coordinates: false = JNow (default), true = J2000
  int encoderCounts = 36000;         // Basic Encoder protocol counts per turn
  // Misc
  bool setupDone = false;

  double fieldRadiusDeg() const;     // true field of the current eyepiece / 2
};

void initDefaults(Settings& s);
json::Value toJson(const Settings& s, bool includeSecrets);
// Applies the keys present in `j` on top of `s` (a patch). Values are clamped to their ranges.
// Returns false and sets `err` only for structurally wrong input.
bool applyJson(Settings& s, const json::Value& j, std::string& err);

// Driver configuration for TMC axis i (0 az, 1 alt).
hw::tmc2209::DriverConfig driverConfig(const Settings& s, int i);

}  // namespace dob::app
