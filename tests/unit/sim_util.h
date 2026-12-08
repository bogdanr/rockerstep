// Helpers for tests that drive the whole app against the simulated telescope (sim::SimRunner).
#pragma once
#include <cmath>
#include <cstdio>
#include <mutex>

#include "app/app.h"
#include "astro/astro.h"
#include "model/model.h"
#include "sim_hal.h"

namespace simtest {

struct Star {
  const char* name;
  double ra, dec;  // J2000 degrees
};
inline const Star kCapella{"Capella", 79.1723, 45.9980};
inline const Star kDeneb{"Deneb", 310.3580, 45.2803};
inline const Star kAldebaran{"Aldebaran", 68.9802, 16.5093};
inline const Star kVega{"Vega", 279.2347, 38.7837};
inline const Star kM31{"M31", 10.6847, 41.2690};
inline const Star kM42{"M42", 83.8221, -5.3911};
inline const Star kM45{"M45", 56.75, 24.1167};

// 2026-12-10 20:00 UTC: Capella, Deneb, Aldebaran, M31 and M45 are up from Bucharest.
inline int64_t kTestUtc() { return dob::astro::unixUsFromCivil(2026, 12, 10, 20, 0, 0); }

inline dob::app::RpcResult call(dob::sim::SimRunner& r, const char* m, const char* args = "{}") {
  return r.app.rpc(m, dob::json::Value::parse(args), 1);
}

// Encoder zero like the setup wizard would set it; time optional (phone time).
inline void setup(dob::sim::SimRunner& r, bool setTime = true) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), R"({"axes":[{"encZero":%.9f},{"encZero":%.9f}]})", r.world.p[0].encZero / dob::kDeg,
                r.world.p[1].encZero / dob::kDeg);
  call(r, "settings.set", buf);
  if (setTime) {
    std::snprintf(buf, sizeof(buf), R"({"utcMs":%lld,"tzMin":120})", static_cast<long long>(kTestUtc() / 1000));
    call(r, "time.set", buf);
  }
  r.run(2.0);
}

// Pushes the scope by hand onto a star (true optical axis on the star), lets go, waits for the drives.
inline void pushOnto(dob::sim::SimRunner& r, const Star& s) {
  using namespace dob;
  for (int k = 0; k < 4000; k++) {
    int64_t utc = r.app.utcNow();
    Vec3 h = model::observedVector(r.world.site, utc, s.ra * kDeg, s.dec * kDeg);
    double az, alt, tAz, tAlt;
    anglesFromVec(h, az, alt);
    model::horizonToEncoder(r.world.truth, az, alt, tAz, tAlt);
    double e0 = wrapPi(tAz - r.world.axis[0]), e1 = tAlt - r.world.axis[1];
    {
      std::lock_guard<std::mutex> lk(r.hal.worldMutex());
      if (std::fabs(e0) < 0.05 * kDeg && std::fabs(e1) < 0.05 * kDeg) {
        r.world.axis[0] = r.world.axis[0] + e0;
        r.world.axis[1] = tAlt;
        r.world.push[0] = r.world.push[1] = 0;
        break;
      }
      double s0 = clampd(e0 * 5, -8 * kDeg, 8 * kDeg), s1 = clampd(e1 * 5, -8 * kDeg, 8 * kDeg);
      if (std::fabs(s0) < 0.2 * kDeg && std::fabs(e0) > 0) s0 = std::copysign(0.2 * kDeg, e0);
      if (std::fabs(s1) < 0.2 * kDeg && std::fabs(e1) > 0) s1 = std::copysign(0.2 * kDeg, e1);
      r.world.push[0] = std::fabs(e0) < 0.01 * kDeg ? 0 : s0;
      r.world.push[1] = std::fabs(e1) < 0.01 * kDeg ? 0 : s1;
    }
    r.run(0.02);
  }
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = r.world.push[1] = 0;
  }
  r.run(2.5);
}

inline double errorTo(dob::sim::SimRunner& r, const Star& s) {
  return r.world.errorTo(s.ra * dob::kDeg, s.dec * dob::kDeg, r.app.utcNow());
}

// J2000 degrees -> apparent (JNow) RA hours / Dec degrees at the app's current time and site.
inline void apparent(dob::sim::SimRunner& r, const Star& s, double& raH, double& decD) {
  using namespace dob;
  astro::Frame f = astro::makeFrame(r.app.mount().site(), r.app.utcNow());
  double ra, dec;
  astro::j2000ToApparent(f, s.ra * kDeg, s.dec * kDeg, 0, 0, ra, dec);
  raH = wrap2Pi(ra) / kHourAngle;
  decD = dec / kDeg;
}

// Two-star alignment through the web RPC (centre by hand, then align.add as a sync).
inline void align2(dob::sim::SimRunner& r, const Star& a, const Star& b) {
  char buf[200];
  for (const Star* s : {&a, &b}) {
    pushOnto(r, *s);
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s->ra, s->dec, s->name);
    call(r, "align.add", buf);
  }
}

// Runs until the mount reports `state` (e.g. "tracking"), up to maxS simulated seconds.
inline bool waitState(dob::sim::SimRunner& r, const char* state, double maxS) {
  for (double t = 0; t < maxS; t += 0.25) {
    r.run(0.25);
    if (dob::json::Value::parse(r.app.stateJson())["mount"]["state"].asStr() == state) return true;
  }
  return false;
}

}  // namespace simtest
