// core/astro against astropy (ERFA): 48 random instants 2020-2027, sites and stars (tests/ref/gen_astro_ref.py).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "astro/astro.h"
#include "test.h"
#include "util/units.h"
#include "util/vec.h"

using namespace dob;

namespace {
struct Ref {
  double unixS, dut1, lat, lon, elev, temp, press, ra, dec, pmra, pmdec;
  double gmst, gast, raApp, decApp, az, alt, altRefracted;
};
const Ref kRefs[] = {
#include "astro_ref.inc"
};

double sepArcsec(double lon1, double lat1, double lon2, double lat2) {
  return angleBetween(vecFromAngles(lon1, lat1), vecFromAngles(lon2, lat2)) / kArcsec;
}
}  // namespace

TEST("astro: matches astropy (sidereal time, apparent place, horizon, refraction)") {
  double wGmst = 0, wGast = 0, wApp = 0, wHor = 0, wRefr = 0, wInv = 0;
  int nRefr = 0;
  for (const Ref& r : kRefs) {
    int64_t t = std::llround(r.unixS * 1e6);
    astro::Site s;
    s.lat = r.lat * kDeg;
    s.lon = r.lon * kDeg;
    s.elevM = r.elev;
    s.tempC = r.temp;
    s.pressHpa = r.press;
    s.dut1 = r.dut1;
    wGmst = std::max(wGmst, std::fabs(wrapPi(astro::gmst(t, r.dut1) - r.gmst)) / kArcsec);
    wGast = std::max(wGast, std::fabs(wrapPi(astro::gast(t, r.dut1) - r.gast)) / kArcsec);

    astro::Frame f = astro::makeFrame(s, t);
    double raA, decA;
    astro::j2000ToApparent(f, r.ra * kDeg, r.dec * kDeg, r.pmra, r.pmdec, raA, decA);
    wApp = std::max(wApp, sepArcsec(raA, decA, r.raApp, r.decApp));

    // End to end from the catalogue position, as the planner does it.
    double az, alt;
    astro::apparentToHorizon(f, raA, decA, az, alt);
    wHor = std::max(wHor, sepArcsec(-az, alt, -r.az, r.alt));

    // And back: horizon -> apparent -> J2000 at that date.
    double ra2, dec2, raJ, decJ;
    astro::horizonToApparent(f, az, alt, ra2, dec2);
    astro::apparentToJ2000(f, ra2, dec2, raJ, decJ);
    double years = f.T * 100;
    double raPm = r.ra * kDeg + r.pmra * 1e-3 * kArcsec * years / std::cos(r.dec * kDeg);
    double decPm = r.dec * kDeg + r.pmdec * 1e-3 * kArcsec * years;
    wInv = std::max(wInv, sepArcsec(raJ, decJ, raPm, decPm));

    if (r.alt > 15 * kDeg) {
      nRefr++;
      wRefr = std::max(wRefr, std::fabs(astro::trueToObserved(r.alt, s) - r.altRefracted) / kArcsec);
    }
  }
  std::printf("     vs astropy, worst: GMST %.4f\", GAST %.3f\", apparent place %.3f\", alt/az %.3f\", "
              "round trip %.4f\", refraction above 15 deg %.2f\" (%d stars)\n",
              wGmst, wGast, wApp, wHor, wInv, wRefr, nRefr);
  CHECK(sizeof(kRefs) / sizeof(kRefs[0]) >= 40);
  CHECK(wGmst < 0.01);
  CHECK(wGast < 1.0);
  CHECK(wApp < 1.5);
  CHECK(wHor < 2.0);
  CHECK(wInv < 0.05);
  CHECK(wRefr < 1.0);
  CHECK(nRefr >= 20);
}
