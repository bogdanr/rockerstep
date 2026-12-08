#include "sim_rpc.h"

#include <cmath>

#include "astro/astro.h"
#include "model/model.h"

namespace dob::sim {

namespace {
bool numArg(const json::Value& a, const char* k, double& v) {
  const json::Value* p = a.find(k);
  if (!p || !p->isNumber() || !std::isfinite(p->asNum())) return false;
  v = p->asNum();
  return true;
}
constexpr double kPushMax = 5.0 * kDeg;    // rad/s, how fast the "hand" pushes
constexpr double kPushMin = 0.2 * kDeg;    // faster than the belt breakaway, so the push always slips the drive
constexpr double kPushTimeoutS = 120.0;
}  // namespace

SimControl::SimControl(SimHal& hal, SimWorld& world, app::App& app) : hal_(hal), world_(world), app_(app) {}

bool SimControl::busy() const {
  std::lock_guard<std::mutex> lk(mu_);
  return goal_ != Goal::None;
}

void SimControl::tick(double dt) {
  Goal g;
  double rate[2] = {0, 0}, ra = 0, dec = 0;
  bool release = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    g = goal_;
    if (g == Goal::None) return;
    if (g == Goal::Push) {
      pushLeftS_ -= dt;
      if (pushLeftS_ <= 0) {
        goal_ = Goal::None;
        release = true;
      } else {
        rate[0] = pushRate_[0];
        rate[1] = pushRate_[1];
      }
    } else {
      ra = raJ_;
      dec = decJ_;
      pushToS_ += dt;
      if (pushToS_ > kPushTimeoutS) {
        goal_ = Goal::None;
        release = true;
      }
    }
  }
  if (g == Goal::Push || release) {
    std::lock_guard<std::mutex> lk(hal_.worldMutex());
    world_.push[0] = rate[0];
    world_.push[1] = rate[1];
    return;
  }
  // PushTo: where the optical axis has to go (true sky, true mount geometry).
  int64_t utc = app_.utcNow();
  Vec3 h = model::observedVector(world_.site, utc, ra, dec);
  double az, alt, tAz, tAlt;
  anglesFromVec(h, az, alt);
  model::horizonToEncoder(world_.truth, az, alt, tAz, tAlt);
  bool done = false;
  {
    std::lock_guard<std::mutex> lk(hal_.worldMutex());
    double e[2] = {wrapPi(tAz - world_.axis[0]), tAlt - world_.axis[1]};
    if (std::fabs(e[0]) < 0.05 * kDeg && std::fabs(e[1]) < 0.05 * kDeg) {
      // The last bit: a slow, careful nudge (modelled as exact placement), then let go.
      world_.axis[0] += e[0];
      world_.axis[1] = tAlt;
      world_.push[0] = world_.push[1] = 0;
      done = true;
    } else {
      for (int i = 0; i < 2; i++) {
        double s = clampd(e[i] * 5.0, -kPushMax, kPushMax);
        if (std::fabs(s) < kPushMin) s = std::copysign(kPushMin, e[i]);
        world_.push[i] = std::fabs(e[i]) < 0.01 * kDeg ? 0.0 : s;
      }
    }
  }
  if (done) {
    std::lock_guard<std::mutex> lk(mu_);
    if (goal_ == Goal::PushTo && raJ_ == ra && decJ_ == dec) goal_ = Goal::None;
  }
}

json::Value SimControl::state(const json::Value& args) {
  double axis[2], motor[2], rate[2], push[2], az, altObs, err = NAN;
  bool engaged[2], encPresent[2], motorsOn;
  double mirror, air, hum, batt;
  double ra, dec;
  bool wantErr = numArg(args, "ra", ra) && numArg(args, "dec", dec);
  int64_t utc = app_.utcNow();
  {
    std::lock_guard<std::mutex> lk(hal_.worldMutex());
    for (int i = 0; i < 2; i++) {
      axis[i] = world_.axis[i];
      motor[i] = world_.motor[i];
      rate[i] = world_.rate[i];
      push[i] = world_.push[i];
      engaged[i] = world_.engaged[i];
      encPresent[i] = world_.encPresent[i];
    }
    motorsOn = world_.motorsEnabled;
    mirror = world_.mirrorC;
    air = world_.airC;
    hum = world_.humidity;
    batt = world_.batteryV;
    world_.opticalAxis(az, altObs);
    if (wantErr) err = world_.errorTo(ra * kDeg, dec * kDeg, utc);
  }
  double altTrue = astro::observedToTrue(altObs, world_.site);
  astro::Frame f = astro::makeFrame(world_.site, utc);
  double raApp, decApp, raJ, decJ;
  astro::horizonToApparent(f, az, altTrue, raApp, decApp);
  astro::apparentToJ2000(f, raApp, decApp, raJ, decJ);

  json::Value r = json::Value::object();
  r.set("utc", static_cast<double>(utc / 1000));
  json::Value axes = json::Value::array();
  for (int i = 0; i < 2; i++) {
    json::Value a = json::Value::object();
    a.set("angle", axis[i] / kDeg);
    a.set("motorSteps", motor[i]);
    a.set("stepRate", rate[i]);
    a.set("push", push[i] / kDeg);
    a.set("engaged", engaged[i]);
    a.set("encPresent", encPresent[i]);
    axes.push(a);
  }
  r.set("axes", axes);
  json::Value o = json::Value::object();
  o.set("az", wrap360(az / kDeg));
  o.set("alt", altTrue / kDeg);
  o.set("altObs", altObs / kDeg);
  o.set("ra", wrap360(raJ / kDeg));
  o.set("dec", decJ / kDeg);
  r.set("optical", o);
  if (wantErr) r.set("error", err / kArcmin);
  json::Value s = json::Value::object();
  s.set("mirrorC", mirror);
  s.set("airC", air);
  s.set("humidity", hum);
  s.set("batteryV", batt);
  s.set("fan", static_cast<double>(hal_.fanDuty()));
  s.set("heater", static_cast<double>(hal_.heaterDuty()));
  r.set("sensors", s);
  r.set("motorsEnabled", motorsOn);
  const char* hand = "idle";
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (goal_ == Goal::Push) hand = "push";
    if (goal_ == Goal::PushTo) hand = "pushTo";
  }
  r.set("hand", hand);
  return r;
}

bool SimControl::rpc(const std::string& m, const json::Value& a, app::RpcResult& out) {
  if (m.rfind("sim.", 0) != 0) return false;
  if (m == "sim.state") {
    out = app::RpcResult::okv(state(a));
    return true;
  }
  if (m == "sim.pushTo") {
    double ra, dec;
    if (!numArg(a, "ra", ra) || !numArg(a, "dec", dec) || dec < -90 || dec > 90) {
      out = app::RpcResult::err("BAD_PARAM", "ra and dec (J2000 degrees) are required");
      return true;
    }
    std::lock_guard<std::mutex> lk(mu_);
    goal_ = Goal::PushTo;
    raJ_ = wrap360(ra) * kDeg;
    decJ_ = dec * kDeg;
    pushToS_ = 0;
    out = app::RpcResult::okv();
    return true;
  }
  if (m == "sim.push") {
    double az = 0, alt = 0, ms = 0;
    numArg(a, "az", az);
    numArg(a, "alt", alt);
    if (!numArg(a, "ms", ms) || ms < 0 || ms > 600000 || std::fabs(az) > 30 || std::fabs(alt) > 30) {
      out = app::RpcResult::err("BAD_PARAM", "az, alt (deg/s, |x| <= 30) and ms (0..600000) are required");
      return true;
    }
    std::lock_guard<std::mutex> lk(mu_);
    goal_ = Goal::Push;
    pushRate_[0] = az * kDeg;
    pushRate_[1] = alt * kDeg;
    pushLeftS_ = ms / 1000.0;
    out = app::RpcResult::okv();
    return true;
  }
  if (m == "sim.set") {
    std::lock_guard<std::mutex> lk(hal_.worldMutex());
    double v;
    if (numArg(a, "mirrorC", v)) world_.mirrorC = v;
    if (numArg(a, "airC", v)) world_.airC = v;
    if (numArg(a, "humidity", v)) world_.humidity = clampd(v, 0, 100);
    if (numArg(a, "batteryV", v)) world_.batteryV = clampd(v, 0, 40);
    const json::Value& eng = a["engaged"];
    const json::Value& enc = a["encPresent"];
    for (size_t i = 0; i < 2; i++) {
      if (eng.at(i).isBool()) world_.engaged[i] = eng.at(i).asBool();
      if (enc.at(i).isBool()) world_.encPresent[i] = enc.at(i).asBool();
    }
    out = app::RpcResult::okv();
    return true;
  }
  if (m == "sim.leds") {
    std::vector<uint8_t> grb = hal_.leds();
    json::Value r = json::Value::array();
    for (size_t i = 0; i + 2 < grb.size(); i += 3) r.push(static_cast<int>(grb[i + 1]));
    out = app::RpcResult::okv(r);
    return true;
  }
  out = app::RpcResult::err("UNKNOWN_METHOD", "unknown method " + m);
  return true;
}

}  // namespace dob::sim
