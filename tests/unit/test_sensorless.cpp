// The telescope without angle sensors: motor steps are counted from the level tube.
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;

namespace {
json::Value state(sim::SimRunner& r) { return json::Value::parse(r.app.stateJson()); }

// No sensors on the bus, and the settings say so. The tube really is level.
void noSensors(sim::SimRunner& r) {
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.encPresent[0] = r.world.encPresent[1] = false;
    r.world.axis[1] = 0;
  }
  setup(r);
  CHECK(call(r, "settings.set", R"({"axes":[{"encoder":false},{"encoder":false}]})").ok);
  r.run(0.5);
}
}  // namespace

TEST("sensorless: nothing that needs a position works before the tube is set level") {
  sim::SimRunner r(31);
  noSensors(r);
  json::Value ax = state(r)["mount"]["axes"];
  CHECK(!ax.at(1)["sensor"].asBool(true) && !ax.at(1)["known"].asBool(true));
  CHECK(ax.at(0)["known"].asBool(false));  // azimuth needs no zero
  CHECK_EQ_STR(call(r, "align.capture").code, "NO_LEVEL");
  CHECK_EQ_STR(call(r, "wizard.move", R"({"axis":1,"degrees":5})").code, "NO_LEVEL");
  CHECK(call(r, "wizard.setZero", R"({"axis":1,"angle":0})").ok);
  r.run(0.5);
  CHECK(state(r)["mount"]["axes"].at(1)["known"].asBool(false));
  CHECK(call(r, "align.capture").ok);
}

TEST("sensorless: motor moves count steps, and freeing the drives loses the position") {
  sim::SimRunner r(32);
  noSensors(r);
  CHECK(call(r, "wizard.setZero", R"({"axis":1,"angle":0})").ok);
  r.run(0.5);
  app::RpcResult m = call(r, "wizard.move", R"({"axis":1,"degrees":10,"speed":"half"})");
  CHECK_MSG(m.ok, m.code + " " + m.text);
  r.run(8);
  CHECK_NEAR(state(r)["mount"]["axes"].at(1)["enc"].asNum(), 10.0, 0.1);
  CHECK_NEAR(r.world.axis[1] / kDeg, 10.0, 0.2);
  CHECK(call(r, "mount.drives", R"({"on":false})").ok);
  r.run(0.5);
  CHECK(!state(r)["mount"]["axes"].at(1)["known"].asBool(true));
  CHECK(call(r, "mount.drives", R"({"on":true})").ok);
  r.run(0.5);
  CHECK_EQ_STR(call(r, "align.capture").code, "NO_LEVEL");
}

namespace {
// The user centres a star with the arrows: the motors do all the moving.
bool driveOnto(sim::SimRunner& r, const Star& s) {
  char buf[96];
  call(r, "mount.speed", R"({"index":3})");
  for (int k = 0; k < 3000; k++) {
    Vec3 h = model::observedVector(r.world.site, r.app.utcNow(), s.ra * kDeg, s.dec * kDeg);
    double az, alt, tAz, tAlt;
    anglesFromVec(h, az, alt);
    model::horizonToEncoder(r.world.truth, az, alt, tAz, tAlt);
    double e0 = wrapPi(tAz - r.world.axis[0]) / kDeg, e1 = (tAlt - r.world.axis[1]) / kDeg;
    if (std::fabs(e0) < 0.01 && std::fabs(e1) < 0.01) {
      call(r, "mount.jog", R"({"az":0,"alt":0})");
      return true;
    }
    std::snprintf(buf, sizeof(buf), R"({"az":%f,"alt":%f})", clampd(e0 * 0.1, -1, 1), clampd(e1 * 0.1, -1, 1));
    call(r, "mount.jog", buf);
    r.run(0.05);
  }
  return false;
}
}  // namespace

TEST("sensorless: two-star alignment with the motors, then GoTo and tracking") {
  sim::SimRunner r(33);
  noSensors(r);
  CHECK(call(r, "wizard.setZero", R"({"axis":1,"angle":0})").ok);
  r.run(0.5);
  char buf[160];
  for (const Star& s : {kCapella, kDeneb}) {
    CHECK_MSG(driveOnto(r, s), s.name);
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    app::RpcResult a = call(r, "align.add", buf);
    CHECK_MSG(a.ok, a.code + " " + a.text);
  }
  for (const Star& s : {kM45, kM31}) {
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    app::RpcResult g = call(r, "mount.goto", buf);
    CHECK_MSG(g.ok, g.code + " " + g.text);
    CHECK(waitState(r, "tracking", 120));
    r.run(5);
    double e = errorTo(r, s) / kArcmin;
    r.run(300);
    std::printf("     %s without sensors: %.1f' off, %.1f' after 5 min of tracking\n", s.name, e, errorTo(r, s) / kArcmin);
    CHECK(e < 60);
    CHECK(std::fabs(errorTo(r, s) / kArcmin - e) < 3);
  }
  // Parked motors keep their current, so the count stays true.
  CHECK(call(r, "mount.park").ok);
  CHECK(waitState(r, "parked", 120));
  r.run(1);
  CHECK(r.hal.motorsEnabled());
  // A sensor setting changed: the alignment is void.
  CHECK(call(r, "settings.set", R"({"axes":[{"motorReverse":true},{}]})").ok);
  r.run(1);
  CHECK(!state(r)["align"]["aligned"].asBool(true));
}
