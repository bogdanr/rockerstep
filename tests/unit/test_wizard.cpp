// Setup wizard: range capture -> altitude limits with a margin; guarded motor moves and the hard stop.
#include <cmath>
#include <cstdio>

#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;

namespace {
void push(sim::SimRunner& r, double azDps, double altDps, double seconds) {
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = azDps * kDeg;
    r.world.push[1] = altDps * kDeg;
  }
  r.run(seconds);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = r.world.push[1] = 0;
  }
  r.run(1.5);
}

json::Value waitMove(sim::SimRunner& r) {
  for (int k = 0; k < 400; k++) {
    r.run(0.1);
    app::RpcResult res = call(r, "wizard.motorTestResult");
    if (res.value["done"].asBool() && !res.value["running"].asBool()) return res.value;
  }
  return json::Value();
}
}  // namespace

TEST("wizard: range capture sets the altitude limits 5% inside the measured ends") {
  sim::SimRunner r(21);
  setup(r, false);
  double alt0 = r.app.rpc("wizard.encoders", json::Value::parse("{}"), 1).value.at(1)["angle"].asNum();
  CHECK(call(r, "wizard.range", R"({"action":"start"})").ok);
  push(r, 0, -4, (alt0 - 0) / 4.0);   // down to ~0 deg
  push(r, 0, 4, 85.0 / 4.0);          // up to ~85 deg
  push(r, 8, 0, 2.0);                 // and some azimuth
  app::RpcResult st = call(r, "wizard.range");
  CHECK(st.value["have"].asBool());
  double lo = st.value["altMin"].asNum(), hi = st.value["altMax"].asNum();
  std::printf("     captured altitude range %.1f .. %.1f deg, azimuth span %.1f deg\n", lo, hi,
              st.value["azSpan"].asNum());
  CHECK(hi - lo > 70);
  CHECK(st.value["azSpan"].asNum() > 10);
  app::RpcResult ap = call(r, "wizard.rangeApply", R"({"margin":0.05})");
  CHECK_MSG(ap.ok, ap.text);
  {
    app::Settings s = r.app.settings();
    CHECK(s.axis[1].limits);
    CHECK_NEAR(s.axis[1].limitMin, lo + 0.05 * (hi - lo), 1e-6);
    CHECK_NEAR(s.axis[1].limitMax, hi - 0.05 * (hi - lo), 1e-6);
  }
  // Too small a range is refused.
  CHECK(call(r, "wizard.range", R"({"action":"start"})").ok);
  push(r, 0, 2, 2.0);
  CHECK(!call(r, "wizard.rangeApply").ok);
}

TEST("wizard: motor moves stay inside the safe range, stop on a wrong direction, and stop at once") {
  sim::SimRunner r(22);
  setup(r, false);
  // No safe range yet: altitude moves are refused, azimuth moves are fine.
  CHECK_EQ_STR(call(r, "wizard.move", R"({"axis":1,"degrees":10,"speed":"half"})").code, "NO_LIMITS");
  CHECK(call(r, "settings.set", R"({"axes":[{},{"limits":true,"rangeMeasured":true,"limitMin":5,"limitMax":85}]})").ok);
  double alt = r.app.rpc("wizard.encoders", json::Value::parse("{}"), 1).value.at(1)["angle"].asNum();
  std::printf("     tube at %.1f deg\n", alt);
  // A move that would end past the top is refused before anything moves.
  char buf[96];
  std::snprintf(buf, sizeof(buf), R"({"axis":1,"degrees":%f,"speed":"full"})", 85.0 - alt + 3.0);
  CHECK_EQ_STR(call(r, "wizard.move", buf).code, "OUT_OF_LIMITS");
  // A normal 10 degree move at half speed: measured direction and gear ratio.
  CHECK(call(r, "wizard.move", R"({"axis":1,"degrees":10,"speed":"half"})").ok);
  json::Value res = waitMove(r);
  CHECK(res["moved"].asBool());
  CHECK(res["directionOk"].asBool());
  std::printf("     10 deg move: encoder %.2f deg, ratio %.3f, stop reason '%s'\n", res["encDelta"].asNum(),
              res["ratio"].asNum(), res["stopReason"].asStr().c_str());
  CHECK_EQ_STR(res["stopReason"].asStr(), "");
  // Motor wired the other way round: a move "up" goes down and must stop at the lower limit.
  CHECK(call(r, "settings.set", R"({"axes":[{},{"motorReverse":true}]})").ok);
  r.run(0.5);
  alt = r.app.rpc("wizard.encoders", json::Value::parse("{}"), 1).value.at(1)["angle"].asNum();
  std::snprintf(buf, sizeof(buf), R"({"axis":1,"degrees":%f,"speed":"full"})", std::min(84.0 - alt, 75.0));
  CHECK(call(r, "wizard.move", buf).ok);
  res = waitMove(r);
  double after = r.app.rpc("wizard.encoders", json::Value::parse("{}"), 1).value.at(1)["angle"].asNum();
  std::printf("     reversed motor: stopped at %.2f deg (lower limit 5), reason '%s'\n", after,
              res["stopReason"].asStr().c_str());
  CHECK_EQ_STR(res["stopReason"].asStr(), "limit");
  CHECK(after > 3.5);
  CHECK(!res["directionOk"].asBool(true));
  CHECK(call(r, "settings.set", R"({"axes":[{},{"motorReverse":false}]})").ok);
  // Hard stop in the middle of a 30 degree azimuth move.
  CHECK(call(r, "wizard.move", R"({"axis":0,"degrees":30,"speed":"full"})").ok);
  r.run(2.0);
  CHECK(call(r, "wizard.stop").ok);
  r.run(0.02);
  double rate = std::fabs(r.world.rate[0]);
  res = waitMove(r);
  std::printf("     hard stop: motor rate %.3f steps/s right after, moved %.1f deg of 30\n", rate, res["encDelta"].asNum());
  CHECK(rate < 1e-9);
  CHECK_EQ_STR(res["stopReason"].asStr(), "stopped");
  CHECK(std::fabs(res["encDelta"].asNum()) < 20);
  // The page that started a move disconnects: the move stops.
  CHECK(call(r, "wizard.move", R"({"axis":0,"degrees":30,"speed":"half"})").ok);
  r.run(1.0);
  r.app.clientGone(1);
  res = waitMove(r);
  CHECK_EQ_STR(res["stopReason"].asStr(), "stopped");
}
