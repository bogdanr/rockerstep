// Time scales, sidereal time, precession/nutation/aberration, horizon coordinates and refraction.
//
// Conventions (used everywhere in Rockerstep):
// - Angles are radians unless a name says Deg.
// - Time is UTC as Unix microseconds (int64). UT1 = UTC + site.dut1 (default 0).
// - Longitude is east-positive.
// - "Apparent" RA/Dec = true equator and equinox of date (what LX200 clients call JNow),
//   including annual aberration and nutation; diurnal aberration and polar motion are ignored (< 0.4").
// - Horizon frame: azimuth from North toward East, altitude above the horizon.
//   As a vector: vecFromAngles(az, alt) with x = North, y = East, z = Up.
#pragma once
#include <cstdint>

#include "../util/units.h"
#include "../util/vec.h"

namespace dob::astro {

struct Site {
  double lat = 44.43 * kDeg;   // radians
  double lon = 26.10 * kDeg;   // radians, east-positive
  double elevM = 80;           // metres
  double tempC = 10;           // for refraction
  double pressHpa = 1013.25;   // station pressure; 0 disables refraction
  double dut1 = 0;             // UT1-UTC seconds
};

// Civil calendar helpers (proleptic Gregorian, UTC).
struct Civil {
  int year, month, day, hour, minute;
  double second;
};
int64_t daysFromCivil(int y, unsigned m, unsigned d);
void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d);
Civil civilFromUnixUs(int64_t unixUs);
int64_t unixUsFromCivil(int y, int mo, int d, int h, int mi, double s);

// Julian date (UTC based) and time arguments.
double jdUtc(int64_t unixUs);
double centuriesTT(int64_t unixUs);       // Julian centuries of TT since J2000.0
double daysUT1(int64_t unixUs, double dut1);  // days of UT1 since J2000.0 (JD 2451545.0 UT1)

double earthRotationAngle(double daysUt1);
double gmst(int64_t unixUs, double dut1);   // IAU 2006 Greenwich mean sidereal time
void nutation(double T, double& dpsi, double& deps);  // main terms, ~0.5" accuracy
double meanObliquity(double T);             // IAU 2006
double gast(int64_t unixUs, double dut1);   // apparent sidereal time
double lst(int64_t unixUs, const Site& site);  // local apparent sidereal time

// Everything that depends only on the instant: computed once per planner tick.
struct Frame {
  int64_t unixUs = 0;
  double T = 0;         // TT centuries since J2000
  double lst = 0;       // local apparent sidereal time
  double eps = 0;       // true obliquity
  double dpsi = 0, deps = 0;
  Mat3 PN;              // J2000 mean -> true equator/equinox of date
  Vec3 aberration;      // Earth velocity / c, equatorial of date (radians)
  double sinLat = 0, cosLat = 1;
};
Frame makeFrame(const Site& site, int64_t unixUs);

// Proper motion in mas/yr; pmra includes cos(dec).
void j2000ToApparent(const Frame& f, double ra, double dec, double pmraMas, double pmdecMas, double& raApp,
                     double& decApp);
void apparentToJ2000(const Frame& f, double raApp, double decApp, double& ra, double& dec);

// Apparent (JNow) RA/Dec <-> geometric (unrefracted) azimuth/altitude.
void apparentToHorizon(const Frame& f, double raApp, double decApp, double& az, double& alt);
void horizonToApparent(const Frame& f, double az, double alt, double& raApp, double& decApp);

// Atmospheric refraction (Saemundsson), returned in radians, never negative.
double refraction(double altTrue, const Site& site);
double trueToObserved(double altTrue, const Site& site);
double observedToTrue(double altObserved, const Site& site);

// Sun position (low precision, ~0.01 deg): apparent RA/Dec of date. Used for the "daylight" check.
void sunApparent(double T, double& ra, double& dec);

}  // namespace dob::astro
