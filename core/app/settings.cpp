#include "settings.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "../util/units.h"

namespace dob::app {

namespace {
constexpr const char* kMask = "********";

void getNum(const json::Value& j, const char* k, double& v, double lo, double hi) {
  const json::Value* p = j.find(k);
  if (p && p->isNumber() && std::isfinite(p->asNum())) v = clampd(p->asNum(), lo, hi);
}
void getInt(const json::Value& j, const char* k, int& v, int lo, int hi) {
  const json::Value* p = j.find(k);
  if (p && p->isNumber() && std::isfinite(p->asNum())) v = std::clamp(static_cast<int>(std::lround(p->asNum())), lo, hi);
}
void getFloat(const json::Value& j, const char* k, float& v, float lo, float hi) {
  double d = v;
  getNum(j, k, d, lo, hi);
  v = static_cast<float>(d);
}
void getBool(const json::Value& j, const char* k, bool& v) {
  const json::Value* p = j.find(k);
  if (p && p->isBool()) v = p->asBool();
}
void getStr(const json::Value& j, const char* k, std::string& v, size_t maxLen) {
  const json::Value* p = j.find(k);
  if (p && p->isString() && p->asStr().size() <= maxLen) v = p->asStr();
}
void getHarm(const json::Value& j, const char* k, std::vector<double>& v) {
  const json::Value* p = j.find(k);
  if (!p || !p->isArray()) return;
  v.clear();
  for (size_t i = 0; i < p->size() && i < 16; i++) v.push_back(clampd(p->at(i).asNum(), -5.0, 5.0));
}
int nearestMicrosteps(int m) {
  static const int valid[] = {1, 2, 4, 8, 16, 32, 64, 128, 256};
  int best = 32, bestD = 1 << 30;
  for (int v : valid) {
    int d = std::abs(v - m);
    if (d < bestD) {
      best = v;
      bestD = d;
    }
  }
  return best;
}
json::Value harmJson(const std::vector<double>& v) {
  json::Value a = json::Value::array();
  for (double x : v) a.push(x);
  return a;
}
}  // namespace

double Settings::fieldRadiusDeg() const {
  if (eyepiece >= 0 && eyepiece < static_cast<int>(eyepieces.size()) && focal > 0) {
    const Eyepiece& e = eyepieces[eyepiece];
    double tfov = e.afov * e.focal / focal;
    return std::clamp(tfov / 2.0, 0.02, 2.0);
  }
  return 0.25;
}

void initDefaults(Settings& s) {
  s = Settings{};
  s.axis[0].limits = false;
  s.axis[1].limits = true;
  s.axis[1].limitMin = -5;
  s.axis[1].limitMax = 90;
  s.eyepieces = {Eyepiece{"26 mm (supplied)", 26, 60}};
  s.eyepiece = 0;
  s.leds.brightness = 6;
}

json::Value toJson(const Settings& s, bool secrets) {
  json::Value r = json::Value::object();
  json::Value site = json::Value::object();
  site.set("lat", s.lat);
  site.set("lon", s.lon);
  site.set("elev", s.elev);
  site.set("name", s.siteName);
  site.set("tz", s.tzMinutes);
  r.set("site", site);

  json::Value axes = json::Value::array();
  for (int i = 0; i < 2; i++) {
    const AxisSettings& a = s.axis[i];
    json::Value o = json::Value::object();
    o.set("motorSteps", a.motorSteps);
    o.set("microsteps", a.microsteps);
    o.set("ratio", a.ratio);
    o.set("motorReverse", a.motorReverse);
    o.set("encoder", a.encoder);
    o.set("encReverse", a.encReverse);
    o.set("encZero", a.encZero);
    o.set("runMa", a.runMa);
    o.set("holdMa", a.holdMa);
    o.set("slewMa", a.slewMa);
    o.set("maxSpeed", a.maxSpeed);
    o.set("accel", a.accel);
    o.set("limits", a.limits);
    o.set("rangeMeasured", a.rangeMeasured);
    o.set("limitMin", a.limitMin);
    o.set("limitMax", a.limitMax);
    o.set("switchEnabled", a.switchEnabled);
    o.set("switchEngagedLow", a.switchEngagedLow);
    o.set("harmCos", harmJson(a.harmCos));
    o.set("harmSin", harmJson(a.harmSin));
    o.set("stepsPerDeg", a.stepsPerDeg());
    axes.push(o);
  }
  r.set("axes", axes);

  json::Value drv = json::Value::object();
  drv.set("rsense", s.rsense);
  drv.set("stealthChop", s.stealthChop);
  r.set("drivers", drv);

  json::Value mount = json::Value::object();
  mount.set("parkAlt", s.parkAlt);
  mount.set("parkKeepAz", s.parkKeepAz);
  mount.set("parkAz", s.parkAz);
  mount.set("horizonAlt", s.horizonAlt);
  mount.set("guideRate", s.guideRate);
  json::Value jog = json::Value::array();
  for (double v : s.jog) jog.push(v);
  mount.set("jog", jog);
  r.set("mount", mount);

  json::Value optics = json::Value::object();
  optics.set("aperture", s.aperture);
  optics.set("focal", s.focal);
  json::Value eps = json::Value::array();
  for (const auto& e : s.eyepieces) {
    json::Value o = json::Value::object();
    o.set("name", e.name);
    o.set("focal", e.focal);
    o.set("afov", e.afov);
    eps.push(o);
  }
  optics.set("eyepieces", eps);
  optics.set("eyepiece", s.eyepiece);
  optics.set("fieldRadius", s.fieldRadiusDeg());
  r.set("optics", optics);

  json::Value wifi = json::Value::object();
  wifi.set("apSsid", s.apSsid);
  wifi.set("apPass", secrets ? s.apPass : (s.apPass.empty() ? "" : kMask));
  wifi.set("apChannel", s.apChannel);
  wifi.set("apAlways", s.apAlways);
  json::Value sta = json::Value::array();
  for (const auto& n : s.sta) {
    json::Value o = json::Value::object();
    o.set("ssid", n.ssid);
    o.set("pass", secrets ? n.pass : (n.pass.empty() ? "" : kMask));
    sta.push(o);
  }
  wifi.set("sta", sta);
  wifi.set("hostname", s.hostname);
  r.set("wifi", wifi);

  json::Value th = json::Value::object();
  th.set("fanMode", hw::autoModeName(s.thermal.fanMode));
  th.set("fanHigh", static_cast<double>(s.thermal.fanHigh));
  th.set("fanQuiet", static_cast<double>(s.thermal.fanQuiet));
  th.set("fanOnOff", s.thermal.fanOnOff);
  th.set("deltaHigh", s.thermal.deltaHigh);
  th.set("deltaOff", s.thermal.deltaOff);
  th.set("noSensorMinutes", s.thermal.noSensorMinutes);
  th.set("heaterMode", hw::autoModeName(s.thermal.heaterMode));
  th.set("heaterManual", static_cast<double>(s.thermal.heaterManual));
  th.set("heaterMax", static_cast<double>(s.thermal.heaterMax));
  th.set("spreadStart", s.thermal.spreadStart);
  th.set("spreadFull", s.thermal.spreadFull);
  th.set("mirrorOffset", s.mirrorOffset);
  json::Value ntc = json::Value::object();
  ntc.set("r25", s.ntc.r25);
  ntc.set("beta", s.ntc.beta);
  ntc.set("rParallel", s.ntc.rParallel);
  th.set("ntc", ntc);
  r.set("thermal", th);

  json::Value pw = json::Value::object();
  pw.set("type", hw::batteryTypeName(s.power.type));
  pw.set("customEmpty", s.power.customEmpty);
  pw.set("customFull", s.power.customFull);
  pw.set("rTop", s.divider.rTop);
  pw.set("rBottom", s.divider.rBottom);
  pw.set("calib", s.divider.calib);
  r.set("power", pw);

  json::Value leds = json::Value::object();
  leds.set("rotation", s.leds.rotation);
  leds.set("flipX", s.leds.flipX);
  leds.set("flipY", s.leds.flipY);
  leds.set("serpentine", s.leds.serpentine);
  leds.set("brightness", static_cast<int>(s.leds.brightness));
  leds.set("trayCount", s.leds.trayCount);
  leds.set("trayLevel", static_cast<int>(s.leds.trayLevel));
  leds.set("radar", s.radar);
  r.set("leds", leds);

  json::Value proto = json::Value::object();
  proto.set("lx200J2000", s.lx200J2000);
  proto.set("encoderCounts", s.encoderCounts);
  r.set("proto", proto);
  r.set("setupDone", s.setupDone);
  return r;
}

bool applyJson(Settings& s, const json::Value& j, std::string& err) {
  if (!j.isObject()) {
    err = "settings must be an object";
    return false;
  }
  if (const auto* site = j.find("site"); site && site->isObject()) {
    getNum(*site, "lat", s.lat, -90, 90);
    getNum(*site, "lon", s.lon, -180, 180);
    getNum(*site, "elev", s.elev, -500, 9000);
    getStr(*site, "name", s.siteName, 64);
    getInt(*site, "tz", s.tzMinutes, -14 * 60, 14 * 60);
  }
  if (const auto* axes = j.find("axes"); axes && axes->isArray()) {
    for (size_t i = 0; i < 2 && i < axes->size(); i++) {
      const json::Value& o = axes->at(i);
      if (!o.isObject()) continue;
      AxisSettings& a = s.axis[i];
      getInt(o, "motorSteps", a.motorSteps, 24, 1600);
      if (o.find("microsteps")) {
        int m = a.microsteps;
        getInt(o, "microsteps", m, 1, 256);
        a.microsteps = nearestMicrosteps(m);
      }
      getNum(o, "ratio", a.ratio, 1.0, 5000.0);
      getBool(o, "motorReverse", a.motorReverse);
      getBool(o, "encoder", a.encoder);
      getBool(o, "encReverse", a.encReverse);
      getNum(o, "encZero", a.encZero, -360, 360);
      getNum(o, "runMa", a.runMa, 50, 1700);
      getNum(o, "holdMa", a.holdMa, 0, 1700);
      getNum(o, "slewMa", a.slewMa, 50, 1700);
      getNum(o, "maxSpeed", a.maxSpeed, 0.1, 20);
      getNum(o, "accel", a.accel, 0.1, 20);
      getBool(o, "limits", a.limits);
      getBool(o, "rangeMeasured", a.rangeMeasured);
      getNum(o, "limitMin", a.limitMin, -90, 179);  // altitude can pass straight up (over the top: up to 180)
      getNum(o, "limitMax", a.limitMax, -90, 179);
      if (a.limitMax < a.limitMin + 1) a.limitMax = a.limitMin + 1;
      getBool(o, "switchEnabled", a.switchEnabled);
      getBool(o, "switchEngagedLow", a.switchEngagedLow);
      getHarm(o, "harmCos", a.harmCos);
      getHarm(o, "harmSin", a.harmSin);
    }
  }
  if (const auto* d = j.find("drivers"); d && d->isObject()) {
    getNum(*d, "rsense", s.rsense, 0.05, 1.0);
    getBool(*d, "stealthChop", s.stealthChop);
  }
  if (const auto* m = j.find("mount"); m && m->isObject()) {
    getNum(*m, "parkAlt", s.parkAlt, -5, 90);
    getBool(*m, "parkKeepAz", s.parkKeepAz);
    getNum(*m, "parkAz", s.parkAz, -360, 360);
    getNum(*m, "horizonAlt", s.horizonAlt, -5, 45);
    getNum(*m, "guideRate", s.guideRate, 0.1, 2.0);
    if (const auto* jog = m->find("jog"); jog && jog->isArray()) {
      for (size_t i = 0; i < 4 && i < jog->size(); i++)
        if (jog->at(i).isNumber()) s.jog[i] = clampd(jog->at(i).asNum(), 0, 5000);
    }
  }
  if (const auto* o = j.find("optics"); o && o->isObject()) {
    getNum(*o, "aperture", s.aperture, 20, 2000);
    getNum(*o, "focal", s.focal, 100, 20000);
    if (const auto* eps = o->find("eyepieces"); eps && eps->isArray()) {
      s.eyepieces.clear();
      for (size_t i = 0; i < eps->size() && i < 20; i++) {
        const auto& e = eps->at(i);
        if (!e.isObject()) continue;
        Eyepiece ep;
        getStr(e, "name", ep.name, 40);
        getNum(e, "focal", ep.focal, 1, 100);
        getNum(e, "afov", ep.afov, 20, 120);
        s.eyepieces.push_back(ep);
      }
    }
    getInt(*o, "eyepiece", s.eyepiece, 0, 19);
    if (s.eyepiece >= static_cast<int>(s.eyepieces.size())) s.eyepiece = 0;
  }
  if (const auto* w = j.find("wifi"); w && w->isObject()) {
    getStr(*w, "apSsid", s.apSsid, 32);
    if (const auto* p = w->find("apPass"); p && p->isString() && p->asStr() != kMask) {
      const std::string& v = p->asStr();
      if (v.size() >= 8 && v.size() <= 63) {
        s.apPass = v;
      } else {
        err += "hotspot password must be 8-63 characters; ";
      }
    }
    getInt(*w, "apChannel", s.apChannel, 1, 11);  // 12-13 are not allowed everywhere
    getBool(*w, "apAlways", s.apAlways);
    if (const auto* sta = w->find("sta"); sta && sta->isArray()) {
      std::vector<StaNetwork> list;
      for (size_t i = 0; i < sta->size() && i < 3; i++) {
        const auto& n = sta->at(i);
        StaNetwork net;
        getStr(n, "ssid", net.ssid, 32);
        if (net.ssid.empty()) continue;
        std::string pass = n["pass"].asStr();
        if (pass == kMask) {
          for (const auto& old : s.sta)
            if (old.ssid == net.ssid) pass = old.pass;
        }
        net.pass = pass.size() <= 63 ? pass : "";
        list.push_back(net);
      }
      s.sta = list;
    }
    std::string host = s.hostname;
    getStr(*w, "hostname", host, 31);
    bool okHost = !host.empty();
    for (char c : host)
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) okHost = false;
    if (okHost) s.hostname = host;
    else err += "hostname may only use a-z, 0-9 and '-'; ";
  }
  if (const auto* t = j.find("thermal"); t && t->isObject()) {
    s.thermal.fanMode = hw::autoModeFrom((*t)["fanMode"].asStr(), s.thermal.fanMode);
    getFloat(*t, "fanHigh", s.thermal.fanHigh, 0.1f, 1.0f);
    getFloat(*t, "fanQuiet", s.thermal.fanQuiet, 0.1f, 1.0f);
    getBool(*t, "fanOnOff", s.thermal.fanOnOff);
    getNum(*t, "deltaHigh", s.thermal.deltaHigh, 0.3, 10);
    getNum(*t, "deltaOff", s.thermal.deltaOff, 0.0, 5);
    getNum(*t, "noSensorMinutes", s.thermal.noSensorMinutes, 0, 600);
    s.thermal.heaterMode = hw::autoModeFrom((*t)["heaterMode"].asStr(), s.thermal.heaterMode);
    getFloat(*t, "heaterManual", s.thermal.heaterManual, 0.0f, 1.0f);
    getFloat(*t, "heaterMax", s.thermal.heaterMax, 0.0f, 1.0f);
    getNum(*t, "spreadStart", s.thermal.spreadStart, 1, 15);
    getNum(*t, "spreadFull", s.thermal.spreadFull, 0, 10);
    if (s.thermal.spreadFull > s.thermal.spreadStart - 0.5) s.thermal.spreadFull = s.thermal.spreadStart - 0.5;
    getNum(*t, "mirrorOffset", s.mirrorOffset, -10, 10);
    if (const auto* n = t->find("ntc"); n && n->isObject()) {
      getNum(*n, "r25", s.ntc.r25, 100, 1e6);
      getNum(*n, "beta", s.ntc.beta, 1000, 10000);
      getNum(*n, "rParallel", s.ntc.rParallel, 0, 1e6);
    }
  }
  if (const auto* p = j.find("power"); p && p->isObject()) {
    if (const auto* t = p->find("type"); t && t->isString()) s.power.type = hw::batteryTypeFrom(t->asStr());
    getNum(*p, "customEmpty", s.power.customEmpty, 3, 60);
    getNum(*p, "customFull", s.power.customFull, 3, 60);
    getNum(*p, "rTop", s.divider.rTop, 1000, 1e6);
    getNum(*p, "rBottom", s.divider.rBottom, 100, 1e6);
    getNum(*p, "calib", s.divider.calib, 0.5, 1.5);
  }
  if (const auto* l = j.find("leds"); l && l->isObject()) {
    int rot = s.leds.rotation;
    getInt(*l, "rotation", rot, 0, 270);
    rot = (rot / 90) * 90;
    s.leds.rotation = rot;
    getBool(*l, "flipX", s.leds.flipX);
    getBool(*l, "flipY", s.leds.flipY);
    getBool(*l, "serpentine", s.leds.serpentine);
    int b = s.leds.brightness;
    getInt(*l, "brightness", b, 1, 255);
    s.leds.brightness = static_cast<uint8_t>(b);
    getInt(*l, "trayCount", s.leds.trayCount, 0, 32);
    int tl = s.leds.trayLevel;
    getInt(*l, "trayLevel", tl, 0, 255);
    s.leds.trayLevel = static_cast<uint8_t>(tl);
    std::string radar = s.radar;
    getStr(*l, "radar", radar, 8);
    if (radar == "off" || radar == "auto" || radar == "always") s.radar = radar;
  }
  if (const auto* p = j.find("proto"); p && p->isObject()) {
    getBool(*p, "lx200J2000", s.lx200J2000);
    getInt(*p, "encoderCounts", s.encoderCounts, 1000, 99999);
  }
  getBool(j, "setupDone", s.setupDone);
  return true;
}

hw::tmc2209::DriverConfig driverConfig(const Settings& s, int i) {
  hw::tmc2209::DriverConfig c;
  static const uint8_t kAddr[4] = {1, 3, 0, 2};  // E4: X=1, Y=3, Z=0, E0=2
  c.address = kAddr[i & 3];
  const AxisSettings& a = s.axis[i & 1];
  c.microsteps = a.microsteps;
  c.runMa = a.runMa;
  c.holdMa = a.holdMa;
  c.slewMa = a.slewMa;
  c.rsense = s.rsense;
  c.stealthChop = s.stealthChop;
  c.doubleEdge = true;
  return c;
}

}  // namespace dob::app
