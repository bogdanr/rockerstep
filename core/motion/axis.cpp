#include "axis.h"

#include <cmath>

namespace dob::motion {

double approachRate(double err, double accel, double gain) {
  if (gain <= 0) gain = 1.0;
  double c = accel / gain;
  return sgn(err) * (std::sqrt(2.0 * accel * std::fabs(err) + c * c) - c);
}

void AxisController::reset(double encAngle, int64_t steps, int64_t nowUs) {
  offset_ = encAngle - motorAngle(steps);
  rateCmd_ = 0;
  histHead_ = 0;
  histCount_ = 0;
  lastHistUs_ = nowUs;
  lastMoveUs_ = nowUs;
  lastUs_ = nowUs;
  initialized_ = true;
  st_.enc = encAngle;
  st_.est = encAngle;
  st_.steps = steps;
  st_.tUs = nowUs;
}

void AxisController::configure(const AxisConfig& c) {
  const double before = motorAngle(st_.steps);
  const bool hadSensor = cfg_.sensor;
  const bool rescaled = c.stepsPerRad != cfg_.stepsPerRad || c.motorReverse != cfg_.motorReverse;
  cfg_ = c;
  if (rescaled) {
    offset_ += before - motorAngle(st_.steps);
    histCount_ = 0;
    histHead_ = 0;
  }
  if (cfg_.sensor) {
    st_.homed = true;
    if (!hadSensor) initialized_ = false;  // start again from the encoder
  } else if (hadSensor || !cfg_.needsHome) {
    st_.homed = !cfg_.needsHome;
    freeLatched_ = false;
    st_.slipped = false;
  }
  st_.sensor = cfg_.sensor;
}

void AxisController::setPosition(double angle, bool known) {
  if (cfg_.sensor) return;
  if (known) {
    offset_ = angle - motorAngle(st_.steps);
    st_.est = st_.enc = angle;
  }
  st_.homed = known || !cfg_.needsHome;
}

double AxisController::limitRate(double v, double est) const {
  const double a = 0.8 * cfg_.accel;
  if (v > 0 && limitMax() < 1e8) {
    double room = limitMax() - est;
    double vmax = room > 0 ? std::sqrt(2.0 * a * room) : 0.0;
    if (v > vmax) v = vmax;
  }
  if (v < 0 && limitMin() > -1e8) {
    double room = est - limitMin();
    double vmax = room > 0 ? std::sqrt(2.0 * a * room) : 0.0;
    if (-v > vmax) v = -vmax;
  }
  return v;
}

double AxisController::tick(int64_t nowUs, double encAngle, bool encOk, int64_t steps, const AxisRef& ref) {
  if (!initialized_) {
    if (!encOk) {
      // No encoder yet: start from dead reckoning at angle 0 so the motor can still be stopped safely.
      reset(motorAngle(steps), steps, nowUs);
    } else {
      reset(encAngle, steps, nowUs);
    }
  }
  double dt = static_cast<double>(nowUs - lastUs_) * 1e-6;
  if (dt < 0) dt = 0;
  if (dt > 0.05) dt = 0.05;
  lastUs_ = nowUs;

  const double mot = motorAngle(steps);
  if (!cfg_.sensor) encOk = false;  // whatever is on the bus is not this axis
  const bool forcedFree = ref.mode == AxisMode::Free;

  // Leave Free when the planner asks (new serial) and the axis is not forced free.
  if (freeLatched_ && ref.serial != st_.appliedSerial && !forcedFree) {
    freeLatched_ = false;
    st_.slipped = false;
    if (encOk) offset_ = encAngle - mot;
    histCount_ = 0;
    histHead_ = 0;
    rateCmd_ = 0;
  }
  st_.appliedSerial = ref.serial;
  const bool isFree = freeLatched_ || forcedFree;

  // Estimator.
  if (encOk) {
    if (isFree) {
      offset_ = encAngle - mot;
    } else {
      double innov = encAngle - (mot + offset_);
      double tau = std::fabs(innov) > 0.02 * kDeg ? 0.5 : cfg_.offsetTau;
      double k = dt / tau;
      if (k > 1) k = 1;
      offset_ += innov * k;
    }
  }
  const double est = mot + offset_;

  // History for slip/push detection and the measured rate.
  if (encOk && (histCount_ == 0 || nowUs - lastHistUs_ >= 20000)) {
    hist_[histHead_] = encAngle - mot;
    encHist_[histHead_] = encAngle;
    motHist_[histHead_] = mot;
    histHead_ = (histHead_ + 1) % kHist;
    if (histCount_ < kHist) histCount_++;
    lastHistUs_ = nowUs;
  }
  auto back = [&](int n, const double* h) { return h[(histHead_ - 1 - n + 2 * kHist) % kHist]; };
  // Unexplained motion = encoder motion - motor motion over a window. If the motor moved more than
  // the axis, the drive is slipping (or disengaged); otherwise someone pushed the scope.
  bool event = false, motorLed = false;
  if (encOk && histCount_ > 10) {
    double encOld = back(10, encHist_);  // ~0.2 s ago
    st_.encRate = (encAngle - encOld) / 0.2;
    if (std::fabs(st_.encRate) >= cfg_.stillRate) lastMoveUs_ = nowUs;
    if (!isFree) {
      auto check = [&](int n, double thr) {
        double dEnc = encAngle - back(n, encHist_);
        double dMot = mot - back(n, motHist_);
        double u = dEnc - dMot;
        // Allow a few percent of ratio error (before the wizard has measured the real gear ratio).
        if (std::fabs(u) > thr + 0.03 * std::fabs(dMot)) {
          event = true;
          // Slip: the axis does not follow the motor (stays put, or lags in the same direction).
          // Push: the axis moved on its own (faster than, or against, the motor).
          auto notFollowing = [](double de, double dm) {
            bool sameDir = (de > 0) == (dm > 0);
            return std::fabs(de) < 0.3 * std::fabs(dm) || (sameDir && std::fabs(de) < 0.8 * std::fabs(dm));
          };
          // Judge on the last ~40 ms when the motor moves fast enough (the window may still hold
          // motion from before the drive let go); otherwise on the whole window.
          double dEnc2 = encAngle - back(2, encHist_), dMot2 = mot - back(2, motHist_);
          if (std::fabs(dMot2) > 0.01 * kDeg) {
            motorLed = notFollowing(dEnc2, dMot2);
          } else {
            motorLed = std::fabs(dMot) > 0.5 * thr && notFollowing(dEnc, dMot);
          }
          return true;
        }
        return false;
      };
      if (!check(10, cfg_.pushRate * 0.2) && histCount_ >= kHist) check(kHist - 1, cfg_.slipAngle);
    }
  } else if (!encOk) {
    st_.encRate = 0;
  }
  st_.still = (nowUs - lastMoveUs_) > 1500000;

  if (event && !isFree) {
    freeLatched_ = true;
    st_.slipped = motorLed;
    st_.pushCount++;
    rateCmd_ = 0;
    if (encOk) offset_ = encAngle - mot;
  }

  AxisMode mode = (freeLatched_ || forcedFree) ? AxisMode::Free : ref.mode;
  double v = 0;
  st_.err = 0;
  switch (mode) {
    case AxisMode::Free:
    case AxisMode::Idle:
      v = 0;
      break;
    case AxisMode::Jog:
      v = ref.rate;
      break;
    case AxisMode::Track: {
      double tgt = ref.pos + ref.rate * static_cast<double>(nowUs - ref.t0Us) * 1e-6;
      double e = tgt - est;
      if (cfg_.wrap) e = wrapPi(e);
      st_.err = e;
      st_.target = tgt;
      v = ref.rate + approachRate(e, 0.8 * cfg_.accel, cfg_.trackGain);
      break;
    }
  }
  if (v > cfg_.maxRate) v = cfg_.maxRate;
  if (v < -cfg_.maxRate) v = -cfg_.maxRate;
  v = limitRate(v, est);
  if (mode == AxisMode::Free) {
    rateCmd_ = 0;
  } else {
    double maxDv = cfg_.accel * dt;
    double dv = v - rateCmd_;
    if (dv > maxDv) dv = maxDv;
    if (dv < -maxDv) dv = -maxDv;
    rateCmd_ += dv;
  }
  st_.atLimit = (limitMax() < 1e8 && est >= limitMax() - 1e-5) || (limitMin() > -1e8 && est <= limitMin() + 1e-5);
  if ((limitMax() < 1e8 && est >= limitMax() && rateCmd_ > 0) ||
      (limitMin() > -1e8 && est <= limitMin() && rateCmd_ < 0)) {
    rateCmd_ = 0;
  }

  st_.tUs = nowUs;
  st_.enc = encOk ? encAngle : est;
  st_.est = est;
  st_.rateCmd = rateCmd_;
  st_.steps = steps;
  st_.mode = mode;
  if (!cfg_.sensor) st_.encRate = rateCmd_;
  st_.encOk = encOk || !cfg_.sensor;
  double stepsPerSec = rateCmd_ * cfg_.stepsPerRad;
  return cfg_.motorReverse ? -stepsPerSec : stepsPerSec;
}

}  // namespace dob::motion
