// The mount: targets, GoTo, tracking, joystick, park, guide pulses, push-to information.
// Thread model: motionTick() runs in the fast loop (never blocks); plannerTick() and all commands
// share one mutex.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "../astro/astro.h"
#include "../astro/timekeeper.h"
#include "../model/model.h"
#include "../util/seqlock.h"
#include "axis.h"

namespace dob::motion {

enum class Err : uint8_t {
  Ok = 0,
  NoTime,        // date/time not set
  NotAligned,    // no alignment yet
  BelowHorizon,  // target below the altitude limit
  OutOfLimits,   // target outside the mechanical limits
  Parked,
  NoEncoder,     // encoder not responding
  DriveFree,     // drive disengaged
  BadParam,
  NoTarget,
  NearSun,       // target too close to the Sun while the Sun is up
  NoLevel,       // no altitude sensor, and the tube has not been set level since power-on
};
const char* errCode(Err e);
const char* errText(Err e);

enum class MountState : uint8_t { Idle = 0, Slewing, Tracking, Jogging, Parking, Parked };
const char* stateName(MountState s);

enum class TrackRate : uint8_t { Sidereal = 0, Lunar, Solar };

struct MountConfig {
  AxisConfig axis[2];
  double parkAlt = 89.0 * kDeg;       // encoder altitude of the park position
  bool parkKeepAz = true;             // park keeps the current azimuth
  double parkAz = 0;                  // encoder azimuth when parkKeepAz is false
  double horizonAlt = 0.0 * kDeg;     // lowest true altitude for GoTo and tracking
  double jogRates[4] = {2 * kSiderealRate, 16 * kSiderealRate, 1.0 * kDeg, 5.0 * kDeg};
  double guideRate = 0.5;             // x sidereal
  double arriveTol = 2.0 * kArcmin;   // slew finished when both axes are within this
  double fieldRadius = 0.25 * kDeg;   // eyepiece field radius, for "target in the field"
  int64_t jogTimeoutUs = 450000;      // joystick deadman
};

struct Alert {
  std::string code;   // e.g. "SLIP_AZ"
  std::string text;   // plain words for the user
  int level = 1;      // 0 info, 1 warning, 2 error
  int64_t monoUs = 0;
};

struct TargetInfo {
  bool set = false;
  std::string name;
  double raJ = 0, decJ = 0;        // J2000 (rad)
  double raApp = 0, decApp = 0;    // apparent (rad)
  double az = 0, alt = 0;          // true horizon (rad)
  double dAz = 0, dAlt = 0;        // how far to move each axis (rad, encoder frame)
  double dist = 0;                 // great-circle distance from the current pointing (rad)
  bool inField = false;
  bool reachable = true;
};

struct Pointing {
  bool valid = false;              // needs time + alignment
  double raApp = 0, decApp = 0;
  double raJ = 0, decJ = 0;
  double az = 0, alt = 0;          // true horizon
  double altObs = 0;               // refracted
};

struct MountSnapshot {
  int64_t monoUs = 0;
  int64_t utcUs = 0;
  bool timeValid = false;
  MountState state = MountState::Idle;
  bool tracking = false;           // tracking enabled (or will resume)
  bool aligned = false;
  TrackRate trackRate = TrackRate::Sidereal;
  int jogSpeed = 2;
  Pointing pointing;
  TargetInfo target;
  AxisStatus axes[2];
  bool axisFree[2] = {false, false};      // free by switch/user/slip
  bool axisFreeUser[2] = {false, false};
  bool axisSlipLatched[2] = {false, false};
  double lst = 0;
  std::vector<Alert> alerts;       // active alerts
};

class Mount {
 public:
  explicit Mount(astro::TimeKeeper& time);

  void configure(const MountConfig& c);
  MountConfig config() const;
  void setSite(const astro::Site& s);
  astro::Site site() const;
  void setModel(const model::PointingModel& pm);
  model::PointingModel pointingModel() const;

  // Fast loop: encoder angles (calibrated, unwrapped), validity, step counts -> step rates.
  void motionTick(int64_t nowUs, const double enc[2], const bool encOk[2], const int64_t steps[2], double stepRates[2]);
  // Planner (~20 Hz).
  void plannerTick(int64_t nowUs);

  // Commands. All targets are J2000 unless stated.
  Err gotoSky(double raJ, double decJ, double pmra, double pmdec, const std::string& name);
  Err gotoApparent(double raApp, double decApp, const std::string& name);
  Err gotoAltAz(double az, double altTrue);   // true horizon coordinates
  Err gotoEncoder(double tAz, double tAlt);   // raw axis angles (setup wizard)
  Err setTarget(double raJ, double decJ, double pmra, double pmdec, const std::string& name);  // push-to only
  void clearTarget();
  void stop();
  Err setTracking(bool on);
  Err park();
  void unpark();
  Err jog(double azFrac, double altFrac);     // -1..1 of the selected jog speed
  void jogRate(double azRate, double altRate);  // explicit axis rates (rad/s), LX200 moves; no deadman
  void setJogSpeed(int idx);
  Err guide(int dir, int ms);                 // dir: 0 N, 1 S, 2 E, 3 W
  bool guiding() const;
  void setTrackRate(TrackRate r);
  void setDriveFree(int axis, bool free);      // user toggle
  void setDriveSwitch(int axis, bool engaged); // drive sensor input
  void drivesOn();                             // clear slip latches and user-free flags

  // Current axis angles (fused, or counted from motor steps), for alignment captures. False when an
  // angle is not known; positionError() says why.
  bool currentEncoder(double& tAz, double& tAlt) const;
  Err positionError() const;
  AxisStatus axisStatus(int axis) const { return statusShared_[axis & 1].load(); }
  // Without a sensor: says where an axis stands now (rad), or that nobody knows. Stops the mount.
  void setAxisPosition(int axis, double angle);
  void losePosition(int axis);
  // True once after the position of an axis without a sensor was lost: the alignment is void.
  bool takePositionLost() { return positionLost_.exchange(false); }
  Pointing pointingNow() const;
  MountSnapshot snapshot() const;
  bool isSlewing() const;
  bool isParked() const;

  // Converts encoder angles to sky coordinates at a UTC time with the current model.
  Pointing encoderToSky(double tAz, double tAlt, int64_t utcUs) const;
  // Converts a J2000 target to encoder angles at a UTC time; false if not possible.
  bool skyToEncoder(double raJ, double decJ, double pmra, double pmdec, int64_t utcUs, double& tAz, double& tAlt,
                    double* altTrue = nullptr) const;

 private:
  struct SkyTarget {
    double raJ = 0, decJ = 0, pmra = 0, pmdec = 0;
    std::string name;
    double raOff = 0, decOff = 0;   // guide/drift offsets in apparent coordinates
  };
  enum class GotoKind : uint8_t { None, Sky, Encoder };

  Err checkReady() const;
  void stopLocked();
  void losePositionLocked(int axis);
  void computeRefsLocked(int64_t nowUs, const astro::Frame* f, const AxisStatus st[2]);
  bool targetEncoderLocked(const SkyTarget& t, const astro::Frame& f, double& tAz, double& tAlt, double& altTrue) const;
  Pointing pointingLocked(double tAz, double tAlt, const astro::Frame& f) const;
  void retargetCurrentLocked(int64_t nowUs);
  void addAlertLocked(const std::string& code, const std::string& text, int level, int64_t nowUs);
  void clearAlertLocked(const std::string& code);
  void stopJogLocked(int64_t nowUs);
  // Angle between an apparent RA/Dec and the Sun when the Sun is up (> -2 deg), else a large value.
  double sunDistanceLocked(const astro::Frame& f, double raApp, double decApp) const;
  void publishRefsLocked();
  bool axisForcedFree(int i) const { return userFree_[i] || switchFree_[i] || slipLatched_[i]; }

  astro::TimeKeeper& time_;
  mutable std::mutex mu_;
  MountConfig cfg_;
  astro::Site site_;
  model::PointingModel pm_;

  MountState state_ = MountState::Idle;
  bool tracking_ = false;
  bool resumeTracking_ = false;    // re-start tracking after a hand push
  TrackRate trackRate_ = TrackRate::Sidereal;
  GotoKind gotoKind_ = GotoKind::None;
  SkyTarget sky_;                  // GoTo/tracking target
  bool haveSky_ = false;
  double encGoal_[2] = {0, 0};     // encoder GoTo goal
  bool parkAfter_ = false;
  int64_t arriveSinceUs_ = 0;
  int64_t slewStartUs_ = 0;

  TargetInfo pushTarget_;          // shown target (GoTo target or push-to target)
  SkyTarget pushSky_;
  bool havePushSky_ = false;

  int jogSpeed_ = 2;
  double jogAz_ = 0, jogAlt_ = 0;  // rad/s
  int64_t lastJogUs_ = 0;
  bool jogDeadman_ = true;
  bool jogWasTracking_ = false;

  int64_t guideUntilUs_[4] = {0, 0, 0, 0};
  int64_t lastPlannerUs_ = 0;
  int64_t lastSunCheckUs_ = 0;
  double raDrift_ = 0;             // rad/s added to target RA (lunar/solar)

  bool userFree_[2] = {false, false};
  bool switchFree_[2] = {false, false};
  bool slipLatched_[2] = {false, false};
  uint32_t lastPushCount_[2] = {0, 0};
  uint32_t serial_[2] = {0, 0};
  bool wasFree_[2] = {false, false};
  int64_t encBadSinceUs_[2] = {0, 0};

  AxisRef refs_[2];
  std::vector<Alert> alerts_;
  MountSnapshot snap_;

  // Shared with the fast loop.
  SeqLock<AxisRef> refShared_[2];
  SeqLock<AxisStatus> statusShared_[2];
  SeqLock<AxisConfig> cfgShared_[2];
  uint32_t cfgVersionSeen_[2] = {0, 0};
  struct AxisPreset {
    double angle = 0;
    bool known = false;
  };
  SeqLock<AxisPreset> presetShared_[2];
  uint32_t presetVersionSeen_[2] = {0, 0};
  std::atomic<bool> positionLost_{false};
  AxisController axes_[2];
};

}  // namespace dob::motion
