// JSON-RPC methods used by the web interface. See docs/api.md.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "app.h"

namespace dob::app {

namespace {
double numArg(const json::Value& a, const char* k, double def) {
  const json::Value* v = a.find(k);
  return (v && v->isNumber() && std::isfinite(v->asNum())) ? v->asNum() : def;
}
bool has(const json::Value& a, const char* k) {
  const json::Value* v = a.find(k);
  return v && v->isNumber() && std::isfinite(v->asNum());
}
}  // namespace

RpcResult App::motionResult(motion::Err e) {
  if (e == motion::Err::Ok) return RpcResult::okv();
  return RpcResult::err(motion::errCode(e), motion::errText(e));
}

bool App::parseSky(const json::Value& a, double& raJ, double& decJ, std::string& err) {
  if (!has(a, "ra") || !has(a, "dec")) {
    err = "ra and dec (degrees) are required";
    return false;
  }
  double ra = wrap360(a["ra"].asNum()) * kDeg;
  double dec = a["dec"].asNum();
  if (dec < -90 || dec > 90) {
    err = "dec out of range";
    return false;
  }
  dec *= kDeg;
  std::string epoch = a["epoch"].asStr("J2000");
  if (epoch == "JNOW" || epoch == "jnow") {
    if (!time_.valid()) {
      err = "time not set";
      return false;
    }
    astro::Frame f = astro::makeFrame(mount_.site(), utcNow());
    astro::apparentToJ2000(f, ra, dec, raJ, decJ);
  } else {
    raJ = ra;
    decJ = dec;
  }
  return true;
}

RpcResult App::rpc(const std::string& m, const json::Value& a, int clientId) {
  if (clientId != kUsbClient) clientServed_.store(true, std::memory_order_relaxed);
  const int64_t now = hal_.monoUs();
  std::string err;

  // ---------------- time and site
  if (m == "time.set") {
    if (!has(a, "utcMs")) return RpcResult::err("BAD_PARAM", "utcMs is required");
    double ms = a["utcMs"].asNum();
    if (ms < 1.6e12 || ms > 4.2e12) return RpcResult::err("BAD_PARAM", "implausible time");
    setTimeFromClient(static_cast<int64_t>(ms) * 1000, astro::TimeSource::Phone);
    if (has(a, "tzMin")) {
      int tz = static_cast<int>(a["tzMin"].asNum());
      std::lock_guard<std::mutex> lk(settingsMu_);
      if (tz != settings_.tzMinutes && std::abs(tz) <= 14 * 60) {
        settings_.tzMinutes = tz;
        markSettingsDirty();
      }
    }
    return RpcResult::okv();
  }
  if (m == "site.set") {
    if (!has(a, "lat") || !has(a, "lon")) return RpcResult::err("BAD_PARAM", "lat and lon are required");
    json::Value patch = json::Value::object();
    json::Value site = json::Value::object();
    site.set("lat", a["lat"].asNum());
    site.set("lon", a["lon"].asNum());
    if (has(a, "elev")) site.set("elev", a["elev"].asNum());
    if (a["name"].isString()) site.set("name", a["name"].asStr());
    patch.set("site", site);
    std::string w;
    applySettingsPatch(patch, w);
    return RpcResult::okv(toJson(settings(), false)["site"]);
  }

  // ---------------- mount
  if (m == "mount.goto") {
    double raJ, decJ;
    if (!parseSky(a, raJ, decJ, err)) return RpcResult::err("BAD_PARAM", err);
    if (mount_.isParked()) mount_.unpark();
    return motionResult(mount_.gotoSky(raJ, decJ, numArg(a, "pmra", 0), numArg(a, "pmdec", 0), a["name"].asStr()));
  }
  if (m == "mount.gotoAltAz") {
    if (!has(a, "az") || !has(a, "alt")) return RpcResult::err("BAD_PARAM", "az and alt are required");
    if (mount_.isParked()) mount_.unpark();
    return motionResult(mount_.gotoAltAz(wrap360(a["az"].asNum()) * kDeg, a["alt"].asNum() * kDeg));
  }
  if (m == "mount.target") {
    double raJ, decJ;
    if (!parseSky(a, raJ, decJ, err)) return RpcResult::err("BAD_PARAM", err);
    motion::Err e = mount_.setTarget(raJ, decJ, numArg(a, "pmra", 0), numArg(a, "pmdec", 0), a["name"].asStr());
    if (e == motion::Err::Ok && a["radar"].asBool(false)) {
      radarRequested_ = true;
      radarRequestedAtUs_ = now;
    }
    return motionResult(e);
  }
  if (m == "mount.clearTarget") {
    mount_.clearTarget();
    radarRequested_ = false;
    return RpcResult::okv();
  }
  if (m == "mount.stop") {
    mount_.stop();
    return RpcResult::okv();
  }
  if (m == "mount.track") return motionResult(mount_.setTracking(a["on"].asBool(true)));
  if (m == "mount.park") return motionResult(mount_.park());
  if (m == "mount.unpark") {
    mount_.unpark();
    return RpcResult::okv();
  }
  if (m == "mount.jog") {
    double az = clampd(numArg(a, "az", 0), -1, 1), alt = clampd(numArg(a, "alt", 0), -1, 1);
    motion::Err e = mount_.jog(az, alt);
    jogClient_ = (az != 0 || alt != 0) ? clientId : -1;
    return motionResult(e);
  }
  if (m == "mount.speed") {
    int i = static_cast<int>(numArg(a, "index", -1));
    if (i < 0 || i > 3) return RpcResult::err("BAD_PARAM", "index 0..3");
    mount_.setJogSpeed(i);
    return RpcResult::okv();
  }
  if (m == "mount.guide") {
    std::string d = a["dir"].asStr();
    int dir = d == "n" ? 0 : d == "s" ? 1 : d == "e" ? 2 : d == "w" ? 3 : -1;
    if (dir < 0) return RpcResult::err("BAD_PARAM", "dir is n, s, e or w");
    return motionResult(mount_.guide(dir, static_cast<int>(numArg(a, "ms", 0))));
  }
  if (m == "mount.trackRate") {
    std::string r = a["rate"].asStr();
    if (r == "sidereal") mount_.setTrackRate(motion::TrackRate::Sidereal);
    else if (r == "lunar") mount_.setTrackRate(motion::TrackRate::Lunar);
    else if (r == "solar") mount_.setTrackRate(motion::TrackRate::Solar);
    else return RpcResult::err("BAD_PARAM", "rate is sidereal, lunar or solar");
    return RpcResult::okv();
  }
  if (m == "mount.drives") {
    bool on = a["on"].asBool(true);
    int axis = has(a, "axis") ? static_cast<int>(a["axis"].asNum()) : -1;
    if (on) {
      mount_.drivesOn();
    } else {
      for (int i = 0; i < 2; i++)
        if (axis < 0 || axis == i) mount_.setDriveFree(i, true);
    }
    return RpcResult::okv();
  }

  // ---------------- alignment
  if (m == "align.capture") {
    if (!time_.valid()) return RpcResult::err("NO_TIME", motion::errText(motion::Err::NoTime));
    Capture c;
    if (!alignment_.capture(utcNow(), c)) return motionResult(mount_.positionError());
    json::Value r = json::Value::object();
    r.set("id", c.id);
    r.set("t", static_cast<double>(c.unixUs / 1000));
    r.set("mAz", c.mAz / kDeg);
    r.set("mAlt", c.mAlt / kDeg);
    r.set("tAz", c.tAz / kDeg);
    r.set("tAlt", c.tAlt / kDeg);
    return RpcResult::okv(r);
  }
  if (m == "align.add") {
    if (!time_.valid()) return RpcResult::err("NO_TIME", motion::errText(motion::Err::NoTime));
    double raJ, decJ;
    if (!parseSky(a, raJ, decJ, err)) return RpcResult::err("BAD_PARAM", err);
    int cap = has(a, "capture") ? static_cast<int>(a["capture"].asNum()) : -1;
    int id = 0;
    motion::Err e = alignment_.addPoint(cap, utcNow(), raJ, decJ, numArg(a, "pmra", 0), numArg(a, "pmdec", 0),
                                        a["name"].asStr(), &id);
    if (e != motion::Err::Ok) return motionResult(e);
    json::Value r = alignment_.statusJson();
    r.set("id", id);
    return RpcResult::okv(r);
  }
  if (m == "align.remove") {
    if (!alignment_.removePoint(static_cast<int>(numArg(a, "id", -1))))
      return RpcResult::err("BAD_PARAM", "no such point");
    return RpcResult::okv(alignment_.statusJson());
  }
  if (m == "align.clear") {
    alignment_.clearSession();
    return RpcResult::okv(alignment_.statusJson());
  }
  if (m == "align.sameSpot") {
    if (!alignment_.sameSpot()) return RpcResult::err("NO_SAVED", "There is no saved alignment yet.");
    return RpcResult::okv(alignment_.statusJson());
  }
  if (m == "align.status") return RpcResult::okv(alignment_.statusJson());

  // ---------------- sky calibration
  if (m == "calib.add") {
    if (!time_.valid()) return RpcResult::err("NO_TIME", motion::errText(motion::Err::NoTime));
    double raJ, decJ;
    if (!parseSky(a, raJ, decJ, err)) return RpcResult::err("BAD_PARAM", err);
    int id = 0;
    motion::Err e =
        alignment_.calibAdd(utcNow(), raJ, decJ, numArg(a, "pmra", 0), numArg(a, "pmdec", 0), a["name"].asStr(), &id);
    if (e != motion::Err::Ok) return motionResult(e);
    json::Value r = alignment_.statusJson();
    r.set("id", id);
    return RpcResult::okv(r);
  }
  if (m == "calib.remove") {
    if (!alignment_.calibRemove(static_cast<int>(numArg(a, "id", -1))))
      return RpcResult::err("BAD_PARAM", "no such point");
    return RpcResult::okv(alignment_.statusJson());
  }
  if (m == "calib.clear") {
    alignment_.calibClear();
    return RpcResult::okv(alignment_.statusJson());
  }
  if (m == "calib.fit") {
    model::CalibrationResult res = alignment_.calibFit(a["apply"].asBool(false));
    if (!res.ok) return RpcResult::err("FIT_FAILED", res.message);
    json::Value r = alignment_.statusJson();
    r.set("rmsBefore", res.rmsBefore / kArcmin);
    r.set("rmsAfter", res.rmsAfter / kArcmin);
    r.set("applied", a["apply"].asBool(false));
    return RpcResult::okv(r);
  }
  if (m == "calib.reset") {
    alignment_.resetMechanics();
    return RpcResult::okv(alignment_.statusJson());
  }

  // ---------------- settings
  if (m == "settings.get") return RpcResult::okv(toJson(settings(), false));
  if (m == "settings.set") {
    std::string warnings;
    if (!applySettingsPatch(a, warnings)) return RpcResult::err("BAD_PARAM", warnings);
    json::Value r = json::Value::object();
    r.set("settings", toJson(settings(), false));
    r.set("warnings", warnings);
    return RpcResult::okv(r);
  }
  if (m == "settings.reset") {
    {
      std::lock_guard<std::mutex> lk(settingsMu_);
      Settings keep = settings_;
      initDefaults(settings_);
      if (a["keepNetwork"].asBool(true)) {
        settings_.apSsid = keep.apSsid;
        settings_.apPass = keep.apPass;
        settings_.apChannel = keep.apChannel;
        settings_.apAlways = keep.apAlways;
        settings_.sta = keep.sta;
        settings_.hostname = keep.hostname;
      }
      applySettingsLocked();
      saveSettingsLocked();
    }
    mount_.stop();
    for (int i = 0; i < 2; i++) mount_.losePosition(i);  // where steps are counted: the scale may have changed
    alignment_.clearSession();
    return RpcResult::okv(toJson(settings(), false));
  }

  // ---------------- setup wizard
  if (m == "wizard.encoders") {
    json::Value r = json::Value::array();
    for (int i = 0; i < 2; i++) {
      json::Value e = json::Value::object();
      motion::AxisStatus as = mount_.axisStatus(i);
      e.set("ok", enc_[i].ok());
      e.set("fitted", as.sensor);  // false: the angle is counted from motor steps
      e.set("known", as.homed);
      e.set("raw", enc_[i].rawAngle() / kDeg);
      e.set("angle", (as.sensor ? enc_[i].angle() : as.est) / kDeg);
      e.set("crcErrors", static_cast<double>(enc_[i].crcErrors()));
      e.set("status", enc_[i].lastStatus());
      r.push(e);
    }
    return RpcResult::okv(r);
  }
  if (m == "wizard.setZero") {
    // The axis is now at `angle` degrees (e.g. the tube is level: altitude 0).
    int axis = static_cast<int>(numArg(a, "axis", -1));
    if (axis < 0 || axis > 1) return RpcResult::err("BAD_PARAM", "axis 0 or 1");
    double angle = numArg(a, "angle", 0) * kDeg;
    Settings s = settings();
    if (!s.axis[axis].encoder) {  // no sensor: count steps from here
      if (motorTestActive_.load()) return RpcResult::err("BUSY", "A motor is still moving. Wait for it, or press Stop.");
      mount_.setAxisPosition(axis, angle);
      alignment_.clearSession();
      return RpcResult::okv(toJson(s, false)["axes"]);
    }
    if (!enc_[axis].ok()) return RpcResult::err("NO_ENCODER", motion::errText(motion::Err::NoEncoder));
    double zero = hw::EncoderChannel::zeroFor(enc_[axis].rawAngle(), s.axis[axis].encReverse, angle);
    json::Value patch = json::Value::object();
    json::Value axes = json::Value::array();
    for (int i = 0; i < 2; i++) {
      json::Value o = json::Value::object();
      if (i == axis) o.set("encZero", zero / kDeg);
      axes.push(o);
    }
    patch.set("axes", axes);
    std::string w;
    applySettingsPatch(patch, w);
    alignment_.clearSession();  // encoder angles changed meaning
    return RpcResult::okv(toJson(settings(), false)["axes"]);
  }
  if (m == "wizard.motorTest" || m == "wizard.move") {
    // A motor move of one axis, open loop, while the encoder measures the real movement: checks the direction
    // and measures the gear ratio. `speed`: deg/s, or "half" / "full" of the axis' maximum speed.
    int axis = static_cast<int>(numArg(a, "axis", -1));
    if (axis < 0 || axis > 1) return RpcResult::err("BAD_PARAM", "axis 0 or 1");
    Settings s = settings();
    double vmax = s.axis[axis].maxSpeed;
    double speed = a["speed"].isString() ? (a["speed"].asStr() == "full" ? vmax : 0.5 * vmax)
                                         : clampd(numArg(a, "speed", 1.0), 0.05, vmax);
    return startMotorTest(axis, clampd(numArg(a, "degrees", 5), -90, 90), speed, clientId, now);
  }
  if (m == "wizard.stop") {
    // Hard stop: the motor test, any range capture, and the mount.
    {
      std::lock_guard<std::mutex> lk(testMu_);
      if (motorTest_.active) motorTest_.stopRequested = true;
    }
    mount_.stop();
    return RpcResult::okv();
  }
  if (m == "wizard.range") {
    // Range capture: `action` "start" (resets), "stop", or "status" (default).
    std::string act = a["action"].asStr();
    std::lock_guard<std::mutex> lk(rangeMu_);
    if (act == "start") {
      range_ = RangeCapture{};
      range_.active = true;
      rangeActive_ = true;
    } else if (act == "stop") {
      range_.active = false;
      rangeActive_ = false;
    }
    json::Value r = json::Value::object();
    r.set("active", range_.active);
    r.set("have", range_.have);
    if (range_.have) {
      r.set("altMin", range_.min[1] / kDeg);
      r.set("altMax", range_.max[1] / kDeg);
      r.set("azSpan", (range_.max[0] - range_.min[0]) / kDeg);
    }
    const motion::AxisStatus as = mount_.axisStatus(1);
    r.set("alt", as.encOk && as.homed ? json::Value(as.enc / kDeg) : json::Value());
    return RpcResult::okv(r);
  }
  if (m == "wizard.rangeApply") {
    // Altitude limits from the captured range, `margin` (fraction of the range, default 0.05) inside each end.
    double lo, hi;
    {
      std::lock_guard<std::mutex> lk(rangeMu_);
      if (!range_.have) return RpcResult::err("BAD_PARAM", "Move the tube to both ends first.");
      lo = range_.min[1] / kDeg;
      hi = range_.max[1] / kDeg;
      if (hi - lo < 20)  // keep measuring: the user just moves further
        return RpcResult::err("BAD_PARAM", "The tube moved less than 20 degrees. Move it all the way down and all the way up.");
      range_.active = false;
      rangeActive_ = false;
    }
    double margin = clampd(numArg(a, "margin", 0.05), 0.0, 0.2) * (hi - lo);
    json::Value patch = json::Value::object();
    json::Value axes = json::Value::array();
    axes.push(json::Value::object());
    json::Value alt = json::Value::object();
    alt.set("limits", true);
    alt.set("rangeMeasured", true);
    alt.set("limitMin", lo + margin);
    alt.set("limitMax", hi - margin);
    axes.push(alt);
    patch.set("axes", axes);
    std::string w;
    applySettingsPatch(patch, w);
    return RpcResult::okv(toJson(settings(), false)["axes"]);
  }
  if (m == "wizard.motorTestResult") {
    std::lock_guard<std::mutex> lk(testMu_);
    json::Value r = json::Value::object();
    r.set("running", motorTestActive_.load());
    r.set("done", motorTest_.done);
    r.set("axis", motorTest_.axis);
    r.set("stopReason", motorTest_.stopReason);
    r.set("sensor", motorTest_.sensor);
    if (motorTest_.done) {
      Settings s = settings();
      double encDeg = motorTest_.encDelta / kDeg;
      r.set("encDelta", encDeg);
      r.set("steps", static_cast<double>(motorTest_.stepsDelta));
      double motorDeg = static_cast<double>(motorTest_.stepsDelta) / s.axis[motorTest_.axis].stepsPerDeg() *
                        (s.axis[motorTest_.axis].motorReverse ? -1 : 1);
      r.set("expected", motorDeg);
      if (!motorTest_.sensor) return RpcResult::okv(r);  // only the user can tell how the axis moved
      bool moved = std::fabs(encDeg) > 0.05 * std::fabs(motorDeg) && std::fabs(encDeg) > 0.02;
      r.set("moved", moved);
      if (moved) {
        r.set("directionOk", (encDeg > 0) == (motorDeg > 0));
        double measuredRatio = s.axis[motorTest_.axis].ratio * std::fabs(motorDeg / encDeg);
        r.set("ratio", measuredRatio);
      }
    }
    return RpcResult::okv(r);
  }
  if (m == "wizard.setLimit") {
    std::string which = a["which"].asStr();
    if (which != "min" && which != "max") return RpcResult::err("BAD_PARAM", "which is min or max");
    double tAz, tAlt;
    if (!mount_.currentEncoder(tAz, tAlt)) return motionResult(mount_.positionError());
    json::Value patch = json::Value::object();
    json::Value axes = json::Value::array();
    axes.push(json::Value::object());
    json::Value alt = json::Value::object();
    alt.set("limits", true);
    alt.set(which == "min" ? "limitMin" : "limitMax", tAlt / kDeg);
    axes.push(alt);
    patch.set("axes", axes);
    std::string w;
    applySettingsPatch(patch, w);
    return RpcResult::okv(toJson(settings(), false)["axes"]);
  }

  // ---------------- thermal, power, LEDs
  if (m == "thermal.set") {
    json::Value patch = json::Value::object();
    json::Value th = json::Value::object();
    for (const char* k : {"fanMode", "heaterMode"})
      if (a[k].isString()) th.set(k, a[k].asStr());
    for (const char* k : {"heaterManual", "heaterMax", "fanQuiet", "fanHigh"})
      if (has(a, k)) th.set(k, a[k].asNum());
    if (a["fanOnOff"].isBool()) th.set("fanOnOff", a["fanOnOff"].asBool());
    patch.set("thermal", th);
    std::string w;
    applySettingsPatch(patch, w);
    if (has(a, "pauseFanMin")) {
      std::lock_guard<std::mutex> lk(auxMu_);
      double minutes = clampd(a["pauseFanMin"].asNum(), 0, 120);
      sensors_.fanPauseUntilUs = minutes > 0 ? now + static_cast<int64_t>(minutes * 60e6) : 0;
    }
    return RpcResult::okv(toJson(settings(), false)["thermal"]);
  }
  if (m == "thermal.calibrateMirror") {
    double raw, air;
    {
      std::lock_guard<std::mutex> lk(auxMu_);
      raw = sensors_.mirrorRawC;
      air = sensors_.airC;
    }
    if (!std::isfinite(raw) || !std::isfinite(air))
      return RpcResult::err("NO_SENSOR", "Both the mirror and the air sensor must be working.");
    json::Value patch = json::Value::object();
    json::Value th = json::Value::object();
    th.set("mirrorOffset", air - raw);
    patch.set("thermal", th);
    std::string w;
    applySettingsPatch(patch, w);
    return RpcResult::okv();
  }
  if (m == "power.calibrate") {
    double v = numArg(a, "volts", 0);
    double measured;
    {
      std::lock_guard<std::mutex> lk(auxMu_);
      measured = sensors_.batteryV;
    }
    if (!(v > 3) || !std::isfinite(measured) || measured < 3)
      return RpcResult::err("NO_SENSOR", "The battery input is not reading a voltage.");
    Settings s = settings();
    json::Value patch = json::Value::object();
    json::Value p = json::Value::object();
    p.set("calib", s.divider.calib * v / measured);
    patch.set("power", p);
    std::string w;
    applySettingsPatch(patch, w);
    return RpcResult::okv();
  }
  if (m == "leds.radar") {
    radarRequested_ = a["on"].asBool(true);
    radarRequestedAtUs_ = now;
    return RpcResult::okv();
  }
  if (m == "leds.test") {
    ledTestUntilUs_ = now + static_cast<int64_t>(clampd(numArg(a, "seconds", 10), 0, 120) * 1e6);
    return RpcResult::okv();
  }

  // ---------------- network and system
  if (m == "wifi.status") {
    WifiStatus w = hal_.wifiStatus();
    json::Value r = json::Value::object();
    r.set("mode", w.mode);
    r.set("apOn", w.apOn);
    r.set("apSsid", w.apSsid);
    r.set("apIp", w.apIp);
    r.set("apClients", w.apClients);
    r.set("staConnected", w.staConnected);
    r.set("staSsid", w.staSsid);
    r.set("staIp", w.staIp);
    r.set("staRssi", w.staRssi);
    return RpcResult::okv(r);
  }
  if (m == "wifi.scan") {
    bool scanning = false;
    json::Value list = json::Value::array();
    for (const auto& n : hal_.wifiScan(a["start"].asBool(true), scanning)) {
      json::Value o = json::Value::object();
      o.set("ssid", n.ssid);
      o.set("rssi", n.rssi);
      o.set("secure", n.secure);
      list.push(o);
    }
    json::Value r = json::Value::object();
    r.set("networks", list);
    r.set("scanning", scanning);
    return RpcResult::okv(r);
  }
  if (m == "system.info") {
    SysInfo si = hal_.sysInfo();
    json::Value r = json::Value::object();
    r.set("fw", si.fwVersion);
    r.set("build", si.buildDate);
    r.set("idf", si.idfVersion);
    r.set("chip", si.chip);
    r.set("reset", si.resetReason);
    r.set("uptime", static_cast<double>(si.uptimeUs) / 1e6);
    r.set("heapFree", static_cast<double>(si.heapFree));
    r.set("simulator", si.simulator);
    return RpcResult::okv(r);
  }
  if (m == "system.reboot") {
    rebootAtUs_ = now + 1000000;
    return RpcResult::okv();
  }
  if (m == "system.factoryReset") {
    if (!a["confirm"].asBool(false)) return RpcResult::err("BAD_PARAM", "confirm must be true");
    hal_.storeEraseAll();
    rebootAtUs_ = now + 1000000;
    return RpcResult::okv();
  }
  if (m == "diag.get") return RpcResult::okv(diagnostics());
  if (m == "diag.log") return RpcResult::okv(json::Value(logText()));

  // ---------------- user data (lists, logbook, horizon, eyepiece notes)
  if (m == "user.get" || m == "user.set" || m == "user.delete") {
    std::string key = a["key"].asStr();
    if (!validUserKey(key)) return RpcResult::err("BAD_PARAM", "key: 1-12 characters a-z, 0-9, _");
    std::string nvsKey = "u_" + key, v;
    if (m == "user.get") {
      if (!hal_.storeGet(nvsKey.c_str(), v)) return RpcResult::okv(json::Value());
      return RpcResult::okv(json::Value::parse(v));
    }
    std::string idx;
    json::Value keys = json::Value::array();
    if (hal_.storeGet("u__index", idx)) keys = json::Value::parse(idx);
    if (!keys.isArray()) keys = json::Value::array();
    auto& el = keys.elements();
    el.erase(std::remove_if(el.begin(), el.end(), [&](const json::Value& x) { return x.asStr() == key; }), el.end());
    if (m == "user.delete") {
      hal_.storeErase(nvsKey.c_str());
    } else {
      std::string data = a["value"].dump();
      if (data.size() > kUserValueMax) return RpcResult::err("TOO_BIG", "That is too much data to store (16 KB).");
      if (!hal_.storeSet(nvsKey.c_str(), data)) return RpcResult::err("STORE", "Could not save.");
      keys.push(key);
    }
    hal_.storeSet("u__index", keys.dump());
    return RpcResult::okv();
  }
  if (m == "user.list") {
    std::string idx;
    if (!hal_.storeGet("u__index", idx)) return RpcResult::okv(json::Value::array());
    return RpcResult::okv(json::Value::parse(idx));
  }

  return RpcResult::err("UNKNOWN_METHOD", "unknown method " + m);
}

}  // namespace dob::app
