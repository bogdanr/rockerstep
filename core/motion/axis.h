// One telescope axis: encoder truth + stepper motion (dual loop), slip and hand-push detection.
//
// The estimate is motor steps / K + offset, where the offset slowly follows the encoder. Motion between
// encoder samples is therefore as smooth as the stepper, and the encoder removes drift over seconds.
//
// Without an encoder (AxisConfig::sensor = false) the estimate is the step count alone, relative to the
// position given by setPosition(). Pushes and slips cannot be seen then.
#pragma once
#include <cstdint>

#include "../util/units.h"

namespace dob::motion {

struct AxisConfig {
  double stepsPerRad = 789.33 / kDeg;  // motor steps per radian of axis (> 0)
  bool motorReverse = false;           // positive steps move the axis negative
  bool sensor = true;                  // an encoder is fitted; false = count motor steps
  bool needsHome = false;              // without a sensor: the angle means nothing until setPosition()
  double maxRate = 5.0 * kDeg;         // rad/s
  double accel = 2.0 * kDeg;           // rad/s^2
  double trackGain = 1.0;              // 1/s, position correction gain near the target
  bool wrap = false;                   // azimuth: errors taken modulo 2 pi (shortest way)
  double limitMin = -1e9;              // encoder-angle limits (rad); +-1e9 = none
  double limitMax = 1e9;
  double offsetTau = 4.0;              // s, how fast the step count is pulled to the encoder
  double pushRate = 0.08 * kDeg;       // rad/s of unexplained motion that means a hand push
  double slipAngle = 0.2 * kDeg;       // rad of unexplained motion within 2 s that means slipping
  double stillRate = 0.02 * kDeg;      // rad/s below which the axis counts as still
};

enum class AxisMode : uint8_t { Idle = 0, Track, Jog, Free };

// What the planner wants from the axis. Written at ~20 Hz, read by the motion loop.
struct AxisRef {
  AxisMode mode = AxisMode::Idle;
  double pos = 0;      // Track: target encoder angle at t0 (rad)
  double rate = 0;     // Track: target rate (rad/s); Jog: commanded rate (rad/s)
  int64_t t0Us = 0;    // monotonic microseconds of `pos`
  uint32_t serial = 0; // bumps when the planner wants the axis out of Free (re-engage)
};

// What the motion loop reports. Written every tick.
struct AxisStatus {
  int64_t tUs = 0;
  double enc = 0;        // calibrated, unwrapped encoder angle (rad)
  double est = 0;        // fused estimate (rad)
  double rateCmd = 0;    // commanded axis rate (rad/s)
  double encRate = 0;    // measured axis rate (rad/s), 0.2 s window
  double err = 0;        // Track: target - estimate (rad)
  double target = 0;     // Track: target now (rad)
  int64_t steps = 0;
  AxisMode mode = AxisMode::Idle;
  bool encOk = false;    // the angle is live: the encoder answers, or steps are counted (no sensor)
  bool sensor = true;    // as configured
  bool homed = true;     // false: no sensor, and nobody has said yet where the axis stands
  bool still = true;     // no motion for 1.5 s
  bool atLimit = false;
  bool slipped = false;  // last Free entry was a slip (drive not gripping), not a push
  uint32_t pushCount = 0;
  uint32_t appliedSerial = 0;
};

class AxisController {
 public:
  // Keeps the current angle when the step scale or direction changes.
  void configure(const AxisConfig& c);
  const AxisConfig& config() const { return cfg_; }

  // Resets the estimator to the encoder (e.g. at start-up or after a long gap).
  void reset(double encAngle, int64_t steps, int64_t nowUs);

  // Without a sensor: the axis stands at `angle` now (known = true), or its position is lost.
  void setPosition(double angle, bool known);

  // One control step. Returns the step rate to command (steps/s, signed).
  double tick(int64_t nowUs, double encAngle, bool encOk, int64_t steps, const AxisRef& ref);

  const AxisStatus& status() const { return st_; }

 private:
  double motorAngle(int64_t steps) const {
    double a = static_cast<double>(steps) / cfg_.stepsPerRad;
    return cfg_.motorReverse ? -a : a;
  }
  double limitRate(double v, double est) const;
  // The limits mean nothing while the position is unknown.
  double limitMin() const { return st_.homed ? cfg_.limitMin : -1e9; }
  double limitMax() const { return st_.homed ? cfg_.limitMax : 1e9; }

  AxisConfig cfg_;
  AxisStatus st_;
  double offset_ = 0;
  double rateCmd_ = 0;
  bool initialized_ = false;
  int64_t lastUs_ = 0;
  // History of (encoder - motor) for slip/push detection, one sample per 20 ms over 2 s.
  static constexpr int kHist = 101;
  double hist_[kHist] = {};     // encoder - motor
  double encHist_[kHist] = {};  // encoder
  double motHist_[kHist] = {};  // motor
  int histHead_ = 0;
  int histCount_ = 0;
  int64_t lastHistUs_ = 0;
  int64_t lastMoveUs_ = 0;
  bool freeLatched_ = false;
};

// Smooth "square-root law" velocity for a position error: linear (gain k) near zero, sqrt(2 a |e|) far away.
double approachRate(double err, double accel, double gain);

}  // namespace dob::motion
