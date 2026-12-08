// Sun safety: no GoTo near the Sun while it is up, from any client; tracking stops when the target nears the Sun.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "astro/astro.h"
#include "proto/lx200.h"
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;

namespace {
const Star kArcturus{"Arcturus", 213.9153, 19.1824};

// 2026-12-10 10:00 UTC = noon in Bucharest: the Sun is about 22 degrees up in the south.
int64_t noonUtc() { return astro::unixUsFromCivil(2026, 12, 10, 10, 0, 0); }

void setupNoon(sim::SimRunner& r) {
  setup(r, false);
  char buf[96];
  std::snprintf(buf, sizeof(buf), R"({"utcMs":%lld,"tzMin":120})", static_cast<long long>(noonUtc() / 1000));
  CHECK(call(r, "time.set", buf).ok);
  r.run(1.0);
}

void sunJ2000(sim::SimRunner& r, double& raDeg, double& decDeg) {
  astro::Frame f = astro::makeFrame(r.app.mount().site(), r.app.utcNow());
  double ra, dec, raJ, decJ;
  astro::sunApparent(f.T, ra, dec);
  astro::apparentToJ2000(f, ra, dec, raJ, decJ);
  raDeg = raJ / kDeg;
  decDeg = decJ / kDeg;
}
}  // namespace

TEST("safety: GoTo near the Sun is refused while the Sun is up (web, LX200, alt/az)") {
  sim::SimRunner r(7);
  setupNoon(r);
  align2(r, kVega, kArcturus);
  double sra, sdec;
  sunJ2000(r, sra, sdec);
  char buf[160];

  // Web RPC: the Sun itself, and 10 degrees from it.
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"Sun"})", sra, sdec);
  app::RpcResult res = call(r, "mount.goto", buf);
  CHECK(!res.ok);
  CHECK_EQ_STR(res.code, "NEAR_SUN");
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f})", sra, sdec + 10.0);
  res = call(r, "mount.goto", buf);
  CHECK_EQ_STR(res.code, "NEAR_SUN");

  // 25 degrees north of the Sun is fine (it is above the horizon at noon).
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f})", sra, sdec + 25.0);
  res = call(r, "mount.goto", buf);
  CHECK_MSG(res.ok, res.code + ": " + res.text);
  call(r, "mount.stop");

  // Push-to target (Guide me / LED radar) at the Sun.
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"radar":true})", sra, sdec);
  res = call(r, "mount.target", buf);
  CHECK_EQ_STR(res.code, "NEAR_SUN");
  CHECK(!json::Value::parse(r.app.stateJson())["target"]["set"].asBool(false));

  // Horizon GoTo at the Sun's position.
  astro::Frame f = astro::makeFrame(r.app.mount().site(), r.app.utcNow());
  double ra, dec, az, alt;
  astro::sunApparent(f.T, ra, dec);
  astro::apparentToHorizon(f, ra, dec, az, alt);
  std::snprintf(buf, sizeof(buf), R"({"az":%f,"alt":%f})", az / kDeg, alt / kDeg);
  res = call(r, "mount.gotoAltAz", buf);
  CHECK_EQ_STR(res.code, "NEAR_SUN");

  // LX200 (SkySafari / Stellarium): :Sr/:Sd at the Sun's apparent place, then :MS# -> "2<reason>#".
  proto::Lx200 lx(r.app);
  double raH = wrap2Pi(ra) / kHourAngle, decD = dec / kDeg;
  int h = static_cast<int>(raH), m = static_cast<int>((raH - h) * 60), sec = static_cast<int>(((raH - h) * 60 - m) * 60);
  double ad = std::fabs(decD);
  int dd = static_cast<int>(ad), dm = static_cast<int>((ad - dd) * 60), ds = static_cast<int>(((ad - dd) * 60 - dm) * 60);
  char cmd[96];
  std::snprintf(cmd, sizeof(cmd), ":Sr%02d:%02d:%02d#:Sd%c%02d*%02d:%02d#:MS#", h, m, sec, decD < 0 ? '-' : '+', dd, dm, ds);
  std::string reply;
  lx.feed(cmd, std::strlen(cmd), reply);
  CHECK_MSG(reply.size() > 3 && reply.substr(0, 2) == "11" && reply[2] == '2', "LX200 reply: " + reply);
  CHECK(reply.find("Sun") != std::string::npos);
  r.run(1.0);
  CHECK(json::Value::parse(r.app.stateJson())["mount"]["state"].asStr() != "slewing");
}

TEST("safety: tracking stops when the target comes within 10 degrees of the Sun") {
  sim::SimRunner r(8);
  // 07:20 local, 20 min before sunrise: the Sun is ~3 degrees below the horizon, so a GoTo to a point
  // 9.5 degrees straight above it is allowed...
  setup(r, false);
  int64_t t0 = astro::unixUsFromCivil(2026, 12, 10, 5, 20, 0);
  char buf[160];
  std::snprintf(buf, sizeof(buf), R"({"utcMs":%lld,"tzMin":120})", static_cast<long long>(t0 / 1000));
  CHECK(call(r, "time.set", buf).ok);
  r.run(1.0);
  align2(r, kVega, kArcturus);
  astro::Frame f = astro::makeFrame(r.app.mount().site(), r.app.utcNow());
  double sra, sdec, saz, salt;
  astro::sunApparent(f.T, sra, sdec);
  astro::apparentToHorizon(f, sra, sdec, saz, salt);
  CHECK(salt < -2.0 * kDeg && salt > -6.0 * kDeg);
  double ra, dec, raJ, decJ;
  astro::horizonToApparent(f, saz, salt + 9.5 * kDeg, ra, dec);
  astro::apparentToJ2000(f, ra, dec, raJ, decJ);
  char gotoArgs[160];
  std::snprintf(gotoArgs, sizeof(gotoArgs), R"({"ra":%f,"dec":%f,"name":"Mercury"})", raJ / kDeg, decJ / kDeg);
  app::RpcResult res = call(r, "mount.goto", gotoArgs);
  CHECK_MSG(res.ok, res.code + ": " + res.text);
  CHECK(waitState(r, "tracking", 120));
  // ...then the phone corrects the clock to after sunrise: tracking must stop with a red alert.
  std::snprintf(buf, sizeof(buf), R"({"utcMs":%lld,"tzMin":120})",
                static_cast<long long>((r.app.utcNow() + 3600LL * 1000000) / 1000));
  CHECK(call(r, "time.set", buf).ok);
  r.run(3.0);
  json::Value st = json::Value::parse(r.app.stateJson());
  CHECK_EQ_STR(st["mount"]["state"].asStr(), "idle");
  bool alert = false;
  const json::Value& al = st["alerts"];
  for (size_t i = 0; i < al.size(); i++)
    if (al.at(i)["code"].asStr() == "SUN" && al.at(i)["level"].asInt() == 2) alert = true;
  CHECK(alert);
  // A new GoTo there is refused now that the Sun is up.
  CHECK_EQ_STR(call(r, "mount.goto", gotoArgs).code, "NEAR_SUN");
}
