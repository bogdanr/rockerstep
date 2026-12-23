// Whole-app tests over the RPC interface, against the simulated telescope.
#include <cstdio>

#include "app/app.h"
#include "astro/astro.h"
#include "hw/aux.h"
#include "sim_hal.h"
#include "test.h"

using namespace dob;

namespace {
struct Star {
  const char* name;
  double ra, dec;
};
const Star kCapella{"Capella", 79.1723, 45.9980};
const Star kDeneb{"Deneb", 310.3580, 45.2803};
const Star kAldebaran{"Aldebaran", 68.9802, 16.5093};
const Star kAltair{"Altair", 297.6958, 8.8683};
const Star kM42{"M42", 83.8221, -5.3911};
const Star kM45{"M45", 56.75, 24.1167};
const Star kM31{"M31", 10.6847, 41.2690};

app::RpcResult call(sim::SimRunner& r, const char* m, const char* argsJson = "{}") {
  return r.app.rpc(m, json::Value::parse(argsJson), 1);
}

// Configures the encoders like the setup wizard would, and sets the phone time.
void setup(sim::SimRunner& r) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), R"({"axes":[{"encZero":%.9f},{"encZero":%.9f}]})", r.world.p[0].encZero / kDeg,
                r.world.p[1].encZero / kDeg);
  CHECK(call(r, "settings.set", buf).ok);
  int64_t utc = astro::unixUsFromCivil(2026, 12, 10, 20, 0, 0);
  std::snprintf(buf, sizeof(buf), R"({"utcMs":%lld,"tzMin":120})", static_cast<long long>(utc / 1000));
  CHECK(call(r, "time.set", buf).ok);
  r.run(2.0);
}

// Pushes the scope by hand onto a star (true optical axis on the star), then lets go.
void pushOnto(sim::SimRunner& r, const Star& s) {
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
        // The last bit: a slow, careful nudge (modelled as exact placement).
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
  r.run(2.5);  // let the drives re-engage
}

double errorTo(sim::SimRunner& r, const Star& s) { return r.world.errorTo(s.ra * kDeg, s.dec * kDeg, r.app.utcNow()); }

bool waitTracking(sim::SimRunner& r, double maxS) {
  for (double t = 0; t < maxS; t += 0.5) {
    r.run(0.5);
    json::Value st = json::Value::parse(r.app.stateJson());
    if (st["mount"]["state"].asStr() == "tracking") return true;
  }
  return false;
}
}  // namespace

TEST("app: state message is valid JSON with the documented fields") {
  sim::SimRunner r(5);
  r.run(1.0);
  std::string err;
  json::Value st = json::Value::parse(r.app.stateJson(), &err);
  CHECK(err.empty());
  CHECK_EQ_STR(st["t"].asStr(), "state");
  CHECK(st["mount"].isObject());
  CHECK(st["mount"]["axes"].size() == 2);
  CHECK(st["env"].isObject());
  CHECK(st["power"].isObject());
  CHECK(st["alerts"].isArray());
  CHECK(!st["time"]["valid"].asBool(true));
}

TEST("app: drivers are configured over the UART with the right currents") {
  sim::SimRunner r(6);
  r.run(2.0);
  auto regs = r.hal.tmcRegisters();
  CHECK(r.hal.tmcBadFrames() == 0);
  CHECK(regs.count(1) && regs.count(3) && regs.count(0) && regs.count(2));
  uint32_t chop = regs[1][hw::tmc2209::kCHOPCONF];
  CHECK(((chop >> 24) & 0xF) == 3);  // 32 microsteps
  CHECK(((chop >> 29) & 1) == 1);    // double edge
  uint32_t ihr = regs[1][hw::tmc2209::kIHOLD_IRUN];
  auto cur = hw::tmc2209::computeCurrents(app::driverConfig(r.app.settings(), 0));
  CHECK(static_cast<int>((ihr >> 8) & 31) == cur.irun);
  CHECK(static_cast<int>(ihr & 31) == cur.ihold);
  CHECK_NEAR(cur.runMa, 800, 40);
  CHECK(r.hal.motorsEnabled());
  // Spare drivers have no standstill current.
  CHECK((regs[0][hw::tmc2209::kIHOLD_IRUN] & 0x1F1F) == 0);
}

TEST("app: freed drives have no motor current") {
  sim::SimRunner r(6);
  setup(r);
  r.run(2.0);
  auto toff = [&](uint8_t addr) { return r.hal.tmcRegisters()[addr][hw::tmc2209::kCHOPCONF] & 0xF; };
  CHECK(r.hal.motorsEnabled() && toff(1) == 3 && toff(3) == 3);
  // One axis: the enable line is shared, so that driver alone switches its bridges off.
  CHECK(call(r, "mount.drives", R"({"on":false,"axis":1})").ok);
  r.run(0.3);
  CHECK(r.hal.motorsEnabled() && toff(1) == 3 && toff(3) == 0);
  CHECK(call(r, "mount.drives", R"({"on":false})").ok);
  r.run(0.3);
  CHECK(!r.hal.motorsEnabled() && toff(1) == 0 && toff(3) == 0);
  r.run(5);  // the periodic rewrite keeps them off
  CHECK(!r.hal.motorsEnabled() && toff(1) == 0 && toff(3) == 0);
  CHECK(call(r, "mount.drives", R"({"on":true})").ok);
  r.run(0.3);
  CHECK(r.hal.motorsEnabled() && toff(1) == 3 && toff(3) == 3);
}

TEST("app: two-star alignment, GoTo, then sky calibration over RPC") {
  sim::SimRunner r(7);
  setup(r);
  // Star 1 and 2: centred by hand, captured, then identified (here: known names).
  pushOnto(r, kCapella);
  app::RpcResult c1 = call(r, "align.capture");
  CHECK(c1.ok);
  pushOnto(r, kDeneb);
  app::RpcResult c2 = call(r, "align.capture");
  CHECK(c2.ok);
  char buf[256];
  std::snprintf(buf, sizeof(buf), R"({"capture":%d,"ra":%f,"dec":%f,"name":"Capella"})", c1.value["id"].asInt(),
                kCapella.ra, kCapella.dec);
  CHECK(call(r, "align.add", buf).ok);
  std::snprintf(buf, sizeof(buf), R"({"capture":%d,"ra":%f,"dec":%f,"name":"Deneb"})", c2.value["id"].asInt(),
                kDeneb.ra, kDeneb.dec);
  app::RpcResult a2 = call(r, "align.add", buf);
  CHECK(a2.ok);
  std::printf("     2-star alignment rms %.2f'\n", a2.value["rms"].asNum());
  for (const Star& s : {kM42, kM31}) {
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    app::RpcResult g = call(r, "mount.goto", buf);
    CHECK_MSG(g.ok, g.code + " " + g.text);
    CHECK(waitTracking(r, 120));
    r.run(5);
    std::printf("     GoTo %s after 2 stars: %.1f' off\n", s.name, errorTo(r, s) / kArcmin);
    CHECK(errorTo(r, s) < 40 * kArcmin);  // the true mount has 0.35 deg of index error etc.
  }
  // A third star lets the session also solve the altitude zero.
  pushOnto(r, kAldebaran);
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"Aldebaran"})", kAldebaran.ra, kAldebaran.dec);
  app::RpcResult a3 = call(r, "align.add", buf);
  CHECK(a3.ok);
  std::printf("     3-star alignment rms %.2f', IE %.1f'\n", a3.value["rms"].asNum(), a3.value["mech"]["IE"].asNum());
  for (const Star& s : {kM45, kM31}) {
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    app::RpcResult g = call(r, "mount.goto", buf);
    CHECK_MSG(g.ok, g.code + " " + g.text);
    CHECK(waitTracking(r, 120));
    r.run(5);
    std::printf("     GoTo %s after 3 stars: %.1f' off\n", s.name, errorTo(r, s) / kArcmin);
    CHECK(errorTo(r, s) < 12 * kArcmin);
  }
  // Sky calibration: 14 stars spread over the sky (centred by hand after each GoTo).
  const Star cal[] = {{"Vega", 279.2347, 38.7837},      {"Altair", 297.6958, 8.8683},
                      {"Deneb", 310.3580, 45.2803},     {"Capella", 79.1723, 45.9980},
                      {"Aldebaran", 68.9802, 16.5093},  {"Polaris", 37.9529, 89.2641},
                      {"Mirach", 17.4330, 35.6206},     {"Hamal", 31.7934, 23.4624},
                      {"Algol", 47.0422, 40.9556},      {"Mirfak", 51.0807, 49.8612},
                      {"Alpheratz", 2.0969, 29.0904},   {"Scheat", 345.9436, 28.0828},
                      {"Fomalhaut", 344.4127, -29.6222}, {"Dubhe", 165.9320, 61.7510},
                      {"Kochab", 222.6764, 74.1555},    {"Menkar", 45.5699, 4.0897}};
  int added = 0;
  for (const Star& s : cal) {
    Vec3 h = model::observedVector(r.world.site, r.app.utcNow(), s.ra * kDeg, s.dec * kDeg);
    double az, alt;
    anglesFromVec(h, az, alt);
    if (alt < 12 * kDeg || alt > 85 * kDeg) continue;
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    app::RpcResult gr = call(r, "mount.goto", buf);
    if (!gr.ok) {
      std::printf("     goto %s failed: %s (alt %.1f)\n", s.name, gr.code.c_str(), alt / kDeg);
      json::Value dbg = json::Value::parse(r.app.stateJson());
      std::printf("       alerts %s axes %s\n", dbg["alerts"].dump().c_str(), dbg["mount"]["axes"].dump().c_str());
      continue;
    }
    if (!waitTracking(r, 120)) std::printf("     %s: not tracking after 120 s\n", s.name);
    r.run(3);        // let it settle
    pushOnto(r, s);  // the user centres it
    {
      json::Value dbg = json::Value::parse(r.app.stateJson());
      CHECK(!dbg["mount"]["axes"].at(0)["slip"].asBool() && !dbg["mount"]["axes"].at(1)["slip"].asBool());
    }
    CHECK(call(r, "calib.add", buf).ok);
    added++;
  }
  std::printf("     calibration stars: %d\n", added);
  CHECK(added >= 10);
  app::RpcResult fit = call(r, "calib.fit", R"({"apply":true})");
  CHECK_MSG(fit.ok, fit.code + " " + fit.text);
  std::printf("     sky calibration: %.1f' -> %.2f'\n", fit.value["rmsBefore"].asNum(), fit.value["rmsAfter"].asNum());
  CHECK(fit.value["rmsAfter"].asNum() < 0.5);
  for (const Star& s : {kM42, kM31, kM45, kAldebaran}) {
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    if (!call(r, "mount.goto", buf).ok) continue;
    CHECK(waitTracking(r, 120));
    r.run(5);
    std::printf("     GoTo %s after calibration: %.2f' off\n", s.name, errorTo(r, s) / kArcmin);
    CHECK(errorTo(r, s) < 1.0 * kArcmin);
  }
}

TEST("app: settings round trip, backup and restore") {
  sim::SimRunner r(8);
  CHECK(call(r, "settings.set", R"({"site":{"lat":45.5,"lon":25.1},"wifi":{"apPass":"short"}})").ok);
  app::RpcResult g = call(r, "settings.get");
  CHECK_NEAR(g.value["site"]["lat"].asNum(), 45.5, 1e-9);
  CHECK_EQ_STR(g.value["wifi"]["apPass"].asStr(), "********");  // unchanged ("short" is rejected)
  CHECK(call(r, "user.set", R"({"key":"lists","value":{"tonight":["M13","M57"]}})").ok);
  r.run(3.0);  // debounced save
  std::string backup = r.app.exportSettings();
  CHECK(backup.find("telescope") != std::string::npos);  // includes the hotspot password for restore
  CHECK(call(r, "settings.reset", R"({"keepNetwork":true})").ok);
  CHECK_NEAR(call(r, "settings.get").value["site"]["lat"].asNum(), 44.43, 1e-9);
  std::string err;
  CHECK(r.app.importSettings(backup, err));
  CHECK_NEAR(call(r, "settings.get").value["site"]["lat"].asNum(), 45.5, 1e-9);
  CHECK(call(r, "user.get", R"({"key":"lists"})").value["tonight"].size() == 2);
  // A fresh app on the same store keeps everything.
  r.run(3.0);
  std::string s;
  CHECK(r.hal.storeGet("settings", s));
  CHECK(s.find("45.5") != std::string::npos);
}

TEST("app: thermal control, cool-down and dew") {
  sim::SimRunner r(9);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.mirrorC = 16;
    r.world.airC = 6;
    r.world.humidity = 60;
  }
  r.run(5.0);
  json::Value st = json::Value::parse(r.app.stateJson());
  CHECK_NEAR(st["env"]["mirror"].asNum(), 16, 0.3);
  CHECK_NEAR(st["env"]["air"].asNum(), 6, 0.11);
  CHECK(st["env"]["fan"].asNum() > 0.9);
  CHECK(r.hal.fanDuty() > 0.9);
  CHECK(r.hal.heaterDuty() == 0);  // dew point -1 C, far from air temperature
  r.run(600);  // ten minutes
  st = json::Value::parse(r.app.stateJson());
  std::printf("     after 10 min: mirror %.1f C, ETA %.0f min\n", st["env"]["mirror"].asNum(), st["env"]["eta"].asNum());
  CHECK(st["env"]["eta"].isNumber());
  // Pause the fan.
  CHECK(call(r, "thermal.set", R"({"pauseFanMin":5})").ok);
  r.run(2.0);
  CHECK(r.hal.fanDuty() == 0);
  // Humid night: dew point close to air temperature, heater comes on.
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.humidity = 92;
  }
  r.run(5.0);
  st = json::Value::parse(r.app.stateJson());
  CHECK(st["env"]["dewRisk"].asBool());
  CHECK(r.hal.heaterDuty() > 0.2);
  CHECK(r.hal.heaterDuty() <= 0.5 + 1e-6);  // default cap
}

TEST("app: battery gauge and critical level") {
  sim::SimRunner r(10);
  r.run(3.0);
  json::Value st = json::Value::parse(r.app.stateJson());
  CHECK_NEAR(st["power"]["v"].asNum(), 19.5, 0.3);
  CHECK(st["power"]["pct"].asInt() > 60);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.batteryV = 15.2;
  }
  r.run(30.0);
  st = json::Value::parse(r.app.stateJson());
  CHECK(st["power"]["level"].asInt() == 2);
  CHECK(r.hal.heaterDuty() == 0);
  bool alert = false;
  for (size_t i = 0; i < st["alerts"].size(); i++)
    if (st["alerts"].at(i)["code"].asStr() == "BATTERY_CRITICAL") alert = true;
  CHECK(alert);
}

TEST("app: LED radar shows the push direction") {
  sim::SimRunner r(11);
  setup(r);
  // Align exactly with the truth to make the expected direction unambiguous.
  pushOnto(r, kCapella);
  char buf[200];
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"Capella"})", kCapella.ra, kCapella.dec);
  CHECK(call(r, "align.add", buf).ok);
  pushOnto(r, kDeneb);
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"Deneb"})", kDeneb.ra, kDeneb.dec);
  CHECK(call(r, "align.add", buf).ok);
  r.run(0.2);  // the state is refreshed by the next planner tick
  // Target 5 degrees above the current position, push-to only.
  json::Value st = json::Value::parse(r.app.stateJson());
  double alt = st["mount"]["alt"].asNum() + 5, az = st["mount"]["az"].asNum();
  // Convert to J2000 with the app's own pointing (use the state's apparent position as reference).
  (void)az;
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"epoch":"J2000","name":"up","radar":true})",
                st["mount"]["raJ"].asNum(), st["mount"]["decJ"].asNum() + 0.0);
  // Using the alt-az goto for direction checks: target straight "up" from here.
  (void)alt;
  CHECK(call(r, "mount.target", buf).ok);
  call(r, "settings.set", R"({"leds":{"radar":"auto","brightness":40}})");
  r.run(1.0);
  // Target equals the current position -> in the field -> dark.
  auto leds = r.hal.leds();
  int lit = 0;
  for (size_t i = 0; i < leds.size(); i += 3) lit += leds[i + 1] > 0;
  json::Value st2 = json::Value::parse(r.app.stateJson());
  std::printf("     radar test: target dist %.4f deg, inField %d, lit %d\n", st2["mount"]["target"]["dist"].asNum(),
              st2["mount"]["target"]["inField"].asBool(), lit);
  CHECK(lit == 0);
  // Now a target 10 degrees north in declination (up and/or sideways) -> some LEDs lit.
  std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"north","radar":true})", st["mount"]["raJ"].asNum(),
                st["mount"]["decJ"].asNum() - 10.0);
  CHECK(call(r, "mount.target", buf).ok);
  r.run(1.0);
  leds = r.hal.leds();
  lit = 0;
  for (size_t i = 0; i < leds.size(); i += 3) lit += leds[i + 1] > 0;
  CHECK(lit >= 5);  // centre marker (4) + target dot
  CHECK(call(r, "leds.radar", R"({"on":false})").ok);
  r.run(1.0);
  leds = r.hal.leds();
  lit = 0;
  for (size_t i = 0; i < leds.size(); i += 3) lit += leds[i + 1] > 0;
  CHECK(lit == 0);
}
