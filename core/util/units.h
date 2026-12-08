// Angle constants and small numeric helpers.
#pragma once
#include <cmath>
#include <cstdint>

namespace dob {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kDeg = kPi / 180.0;        // radians per degree
constexpr double kArcmin = kDeg / 60.0;     // radians per arcminute
constexpr double kArcsec = kDeg / 3600.0;   // radians per arcsecond
constexpr double kHourAngle = kPi / 12.0;   // radians per hour of right ascension
// Sidereal rate in radians per SI second (one turn per sidereal day of 86164.0905 s).
constexpr double kSiderealRate = kTwoPi / 86164.0905;

// Wraps to [0, 2*pi).
inline double wrap2Pi(double a) {
  a = std::fmod(a, kTwoPi);
  if (a < 0) a += kTwoPi;
  if (a >= kTwoPi) a -= kTwoPi;
  return a;
}

// Wraps to [-pi, pi).
inline double wrapPi(double a) {
  a = std::fmod(a + kPi, kTwoPi);
  if (a < 0) a += kTwoPi;
  return a - kPi;
}

inline double wrap360(double d) {
  d = std::fmod(d, 360.0);
  if (d < 0) d += 360.0;
  if (d >= 360.0) d -= 360.0;
  return d;
}

inline double wrap180(double d) {
  d = std::fmod(d + 180.0, 360.0);
  if (d < 0) d += 360.0;
  return d - 180.0;
}

inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline double sgn(double v) { return v > 0 ? 1.0 : (v < 0 ? -1.0 : 0.0); }

// Angle between two angles on the circle, result in [-pi, pi): a - b.
inline double angleDiff(double a, double b) { return wrapPi(a - b); }

}  // namespace dob
