// Simulated telescope: two belt-driven axes with friction drums, absolute encoders with errors and
// noise, a "true" sky model (base orientation, tilt, mechanical errors), and simulated sensors.
#pragma once
#include <cstdint>
#include <random>
#include <vector>

#include "astro/astro.h"
#include "model/model.h"

namespace dob::sim {

struct SimAxisParams {
  double stepsPerRad = 789.33 / 0.017453292519943295;  // true steps per radian
  bool motorReverse = false;
  double creep = 0.0005;        // fraction of motor motion lost in the belt
  double ecc = 0.002;           // drum eccentricity: ratio modulation (position error amplitude, rad)
  double eccPhase = 0.7;
  double encNoise = 3.0 * 4.84813681109536e-6;  // rad RMS
  double encZero = 1.234;       // raw encoder angle at axis 0
  bool encReverse = false;
  std::vector<double> encHarmC, encHarmS;  // encoder error harmonics (rad)
};

class SimWorld {
 public:
  explicit SimWorld(uint32_t seed = 1);

  SimAxisParams p[2];
  model::PointingModel truth;  // true mapping from axis angles to the observed sky
  astro::Site site;            // true site

  // State.
  double axis[2] = {0.3, 0.6};  // true axis angles (rad)
  double motor[2] = {0, 0};     // motor position (steps, continuous)
  double rate[2] = {0, 0};      // commanded step rate (steps/s)
  bool engaged[2] = {true, true};
  double push[2] = {0, 0};      // external push (rad/s); the belt slips while pushing
  double breakaway = 0.05 * 0.017453292519943295;  // pushes slower than this don't slip an engaged belt
  bool encPresent[2] = {true, true};
  bool motorsEnabled = false;

  void setStepRate(int i, double stepsPerSec) { rate[i] = stepsPerSec; }
  int64_t stepPosition(int i) const;
  void advance(double dt);
  // MT6835 frame (6 bytes) for the current axis angle, with noise.
  void encoderFrame(int i, uint8_t rx[6]);
  // Noise-free encoder axis angle as the firmware would compute it with the matching calibration.
  double encoderAngle(int i) const;

  // Observed direction (az, altObs) of the optical axis right now.
  void opticalAxis(double& az, double& altObs) const;
  // Puts the optical axis on a J2000 object at a UTC time (like a user pushing the scope there).
  void pointAt(double raJ, double decJ, int64_t utcUs);
  // Angle between the optical axis and a J2000 object at a UTC time (rad).
  double errorTo(double raJ, double decJ, int64_t utcUs) const;

  // Environment for the sensors.
  double mirrorC = 14, airC = 8, humidity = 70, batteryV = 19.5;
  bool am2302Present = true, ntcPresent = true, dividerPresent = true;

 private:
  std::mt19937 rng_;
  std::normal_distribution<double> noise_{0.0, 1.0};
};

}  // namespace dob::sim
