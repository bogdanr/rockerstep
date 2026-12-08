// Syncs and alt/az GoTos: a sync keeps the scope where it is and reads back exactly; an alt/az GoTo
// settles on its goal.
#include <cmath>
#include <cstdio>

#include "astro/astro.h"
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;

namespace {
// Angle between the mount's reported apparent position and an apparent RA/Dec (radians).
double reportedError(sim::SimRunner& r, double raApp, double decApp) {
  motion::MountSnapshot s = r.app.mount().snapshot();
  return angleBetween(vecFromAngles(s.pointing.raApp, s.pointing.decApp), vecFromAngles(raApp, decApp));
}
}  // namespace

TEST("sync: syncing while tracking keeps the centred object centred (web align.add)") {
  sim::SimRunner r(11);
  setup(r);
  align2(r, kCapella, kDeneb);  // 2-star model: GoTos land ~30' off (altitude zero not solved yet)
  char buf[160];
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"M45"})", kM45.ra, kM45.dec);
  CHECK(call(r, "mount.goto", buf).ok);
  CHECK(waitState(r, "tracking", 120));
  r.run(3);
  double before = errorTo(r, kM45);
  // The user centres M45 with the arrows (here: by hand), tracking resumes, then taps Sync.
  pushOnto(r, kM45);
  CHECK(waitState(r, "tracking", 30));
  double centred = errorTo(r, kM45);
  CHECK(call(r, "align.add", buf).ok);
  r.run(10);
  double after = errorTo(r, kM45);
  std::printf("     M45: %.1f' off after GoTo, %.2f' after centring, %.2f' 10 s after the sync\n", before / kArcmin,
              centred / kArcmin, after / kArcmin);
  CHECK(centred < 0.5 * kArcmin);
  CHECK(after < 1.0 * kArcmin);
  CHECK_EQ_STR(json::Value::parse(r.app.stateJson())["mount"]["state"].asStr(), "tracking");
}

TEST("sync: position reads back the synced coordinates (plate-solve style, 1 degree off)") {
  sim::SimRunner r(12);
  setup(r);
  align2(r, kCapella, kDeneb);
  char buf[160];
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"M31"})", kM31.ra, kM31.dec);
  CHECK(call(r, "mount.goto", buf).ok);
  CHECK(waitState(r, "tracking", 120));
  r.run(2);
  // Sync to coordinates 1 degree away from where the scope points (what ConformU does).
  motion::MountSnapshot s = r.app.mount().snapshot();
  double ra = wrap2Pi(s.pointing.raApp + 0.7 * kDeg / std::cos(s.pointing.decApp));
  double dec = s.pointing.decApp + 0.7 * kDeg;
  CHECK(r.app.syncApparent(ra, dec, "test") == motion::Err::Ok);
  r.run(0.2);
  double e0 = reportedError(r, ra, dec);
  r.run(20);  // still tracking: the reported position follows the sky
  double e1 = reportedError(r, ra, dec);
  std::printf("     reported position after the sync: %.1f\", after 20 s of tracking %.1f\"\n", e0 / kArcsec, e1 / kArcsec);
  CHECK(e0 < 10 * kArcsec);
  CHECK(e1 < 10 * kArcsec);
  // Far from the sync point the fit is unchanged by the local correction.
  model::PointingModel pm = r.app.mount().pointingModel();
  CHECK(pm.haveSync);
  CHECK_NEAR(model::syncWeight(40 * kDeg), 0.0, 1e-12);
  CHECK_NEAR(model::syncWeight(2 * kDeg), 1.0, 1e-12);
  // The forward and inverse mappings agree everywhere, including the fading zone.
  double worst = 0;
  for (double az = 0; az < 360; az += 7.5) {
    for (double alt = 5; alt < 89; alt += 7) {
      double tAz, tAlt, az2, alt2;
      model::horizonToEncoder(pm, az * kDeg, alt * kDeg, tAz, tAlt);
      model::encoderToHorizon(pm, tAz, tAlt, az2, alt2);
      worst = std::max(worst, angleBetween(vecFromAngles(az * kDeg, alt * kDeg), vecFromAngles(az2, alt2)));
    }
  }
  std::printf("     model round trip with the sync correction: worst %.4f\"\n", worst / kArcsec);
  CHECK(worst < 0.05 * kArcsec);
}

TEST("goto: an alt/az GoTo settles on its goal and holds it; a push ends the hold") {
  sim::SimRunner r(13);
  setup(r);
  align2(r, kCapella, kDeneb);
  CHECK(call(r, "mount.gotoAltAz", R"({"az":200,"alt":40})").ok);
  CHECK(waitState(r, "idle", 120));
  r.run(10);
  motion::MountSnapshot s = r.app.mount().snapshot();
  double err = angleBetween(vecFromAngles(s.pointing.az, s.pointing.alt), vecFromAngles(200 * kDeg, 40 * kDeg));
  std::printf("     alt/az GoTo: %.1f\" from the goal 10 s after arrival\n", err / kArcsec);
  CHECK(err < 10 * kArcsec);
  // A hand push moves the scope away; afterwards the mount must not drive back to the old goal.
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = 3 * kDeg;
  }
  r.run(1.0);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = 0;
  }
  r.run(8.0);
  s = r.app.mount().snapshot();
  double moved = std::fabs(wrapPi(s.pointing.az - 200 * kDeg));
  std::printf("     after a 3 deg push: %.2f deg from the old goal (stays where pushed)\n", moved / kDeg);
  CHECK(moved > 1.5 * kDeg);
}
