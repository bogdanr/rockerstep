#include "sim_world.h"

#include <cmath>

#include "hw/devices.h"
#include "util/units.h"

namespace dob::sim {

SimWorld::SimWorld(uint32_t seed) : rng_(seed) {
  p[1].encZero = 4.321;
  p[1].eccPhase = 2.1;
  truth.R = rotZ(37 * kDeg) * rotX(0.6 * kDeg) * rotY(-0.4 * kDeg);
  truth.mech.v[model::MechTerms::kIE] = 0.35 * kDeg;
  truth.mech.v[model::MechTerms::kCA] = 0.15 * kDeg;
  truth.mech.v[model::MechTerms::kNPAE] = -0.05 * kDeg;
  truth.aligned = true;
}

int64_t SimWorld::stepPosition(int i) const { return static_cast<int64_t>(std::llround(motor[i])); }

void SimWorld::advance(double dt) {
  for (int i = 0; i < 2; i++) {
    double ds = motorsEnabled ? rate[i] * dt : 0.0;
    motor[i] += ds;
    double dm = ds / p[i].stepsPerRad * (p[i].motorReverse ? -1.0 : 1.0);
    double d;
    bool slips = push[i] != 0 && (!engaged[i] || std::fabs(push[i]) >= breakaway);
    if (slips) {
      d = push[i] * dt;  // the user overpowers the belt (or the drive is free)
    } else if (engaged[i]) {
      d = dm * (1.0 - p[i].creep) * (1.0 + p[i].ecc * std::cos(axis[i] - p[i].eccPhase));
    } else {
      d = 0;
    }
    axis[i] += d;
  }
}

double SimWorld::encoderAngle(int i) const {
  double a = axis[i];
  for (size_t k = 0; k < p[i].encHarmC.size() && k < p[i].encHarmS.size(); k++)
    a += p[i].encHarmC[k] * std::cos((k + 1.0) * axis[i]) + p[i].encHarmS[k] * std::sin((k + 1.0) * axis[i]);
  return a;
}

void SimWorld::encoderFrame(int i, uint8_t rx[6]) {
  if (!encPresent[i]) {
    for (int k = 0; k < 6; k++) rx[k] = 0xFF;
    return;
  }
  double a = encoderAngle(i) + noise_(rng_) * p[i].encNoise;
  double raw = p[i].encZero + (p[i].encReverse ? -a : a);
  double w = wrap2Pi(raw);
  uint32_t count = static_cast<uint32_t>(std::floor(w / kTwoPi * hw::mt6835::kCounts)) & (hw::mt6835::kCounts - 1);
  hw::mt6835::encodeAngle(count, 0, rx);
}

void SimWorld::opticalAxis(double& az, double& altObs) const {
  model::encoderToHorizon(truth, axis[0], axis[1], az, altObs);
}

void SimWorld::pointAt(double raJ, double decJ, int64_t utcUs) {
  Vec3 h = model::observedVector(site, utcUs, raJ, decJ);
  double az, alt;
  anglesFromVec(h, az, alt);
  double tAz, tAlt;
  model::horizonToEncoder(truth, az, alt, tAz, tAlt);
  axis[0] = axis[0] + wrapPi(tAz - axis[0]);
  axis[1] = tAlt;
}

double SimWorld::errorTo(double raJ, double decJ, int64_t utcUs) const {
  Vec3 h = model::observedVector(site, utcUs, raJ, decJ);
  double az, altObs;
  opticalAxis(az, altObs);
  return angleBetween(h, vecFromAngles(az, altObs));
}

}  // namespace dob::sim
