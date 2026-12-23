// The live state message broadcast to the web interface (~10 per second). See docs/api.md.
#include <cmath>

#include "app.h"

namespace dob::app {

namespace {
void numOrNull(json::Writer& w, const char* k, double v, int decimals) {
  w.key(k);
  if (std::isfinite(v)) w.num(v, decimals);
  else w.null();
}
const char* trackRateName(motion::TrackRate r) {
  switch (r) {
    case motion::TrackRate::Lunar: return "lunar";
    case motion::TrackRate::Solar: return "solar";
    default: return "sidereal";
  }
}
}  // namespace

std::string App::stateJson() {
  clientServed_.store(true, std::memory_order_relaxed);
  motion::MountSnapshot s = mount_.snapshot();
  Settings cfg = settings();
  SensorState sen;
  {
    std::lock_guard<std::mutex> lk(auxMu_);
    sen = sensors_;
  }
  std::string out;
  out.reserve(2400);
  json::Writer w(out);
  w.beginObject();
  w.kv("t", "state");
  w.kvInt("seq", ++stateSeq_);
  w.key("utc");
  if (s.timeValid) w.integer(s.utcUs / 1000);
  else w.null();
  w.key("time").beginObject().kvBool("valid", s.timeValid).kv("src", astro::timeSourceName(time_.source()));
  w.kvInt("tz", cfg.tzMinutes).endObject();

  // Mount.
  w.key("mount").beginObject();
  w.kv("state", motion::stateName(s.state));
  w.kvBool("tracking", s.tracking);
  w.kvBool("aligned", s.aligned);
  w.kvBool("parked", s.state == motion::MountState::Parked);
  w.kvBool("slewing", s.state == motion::MountState::Slewing || s.state == motion::MountState::Parking);
  w.kvInt("speed", s.jogSpeed);
  w.kv("rate", trackRateName(s.trackRate));
  w.kvBool("guiding", mount_.guiding());
  if (s.pointing.valid) {
    w.kv("ra", s.pointing.raApp / kDeg, 5).kv("dec", s.pointing.decApp / kDeg, 5);
    w.kv("raJ", s.pointing.raJ / kDeg, 5).kv("decJ", s.pointing.decJ / kDeg, 5);
  } else {
    w.key("ra").null().key("dec").null().key("raJ").null().key("decJ").null();
  }
  w.kv("az", wrap360(s.pointing.az / kDeg), 4).kv("alt", s.pointing.alt / kDeg, 4);
  w.kv("lst", s.lst / kDeg, 4);
  w.key("axes").beginArray();
  for (int i = 0; i < 2; i++) {
    const motion::AxisStatus& a = s.axes[i];
    w.beginObject();
    w.kv("enc", a.enc / kDeg, 4);
    w.kv("err", a.err / kArcsec, 1);
    w.kv("rate", a.rateCmd / kDeg, 4);
    w.kvBool("ok", a.encOk);
    w.kvBool("sensor", a.sensor);
    w.kvBool("known", a.homed);
    w.kvBool("free", s.axisFree[i]);
    w.kvBool("userFree", s.axisFreeUser[i]);
    w.kvBool("slip", s.axisSlipLatched[i]);
    w.kvBool("limit", a.atLimit);
    w.endObject();
  }
  w.endArray();
  w.key("target");
  if (s.target.set) {
    w.beginObject();
    w.kv("name", s.target.name);
    w.kv("ra", s.target.raApp / kDeg, 5).kv("dec", s.target.decApp / kDeg, 5);
    w.kv("raJ", s.target.raJ / kDeg, 5).kv("decJ", s.target.decJ / kDeg, 5);
    w.kv("az", wrap360(s.target.az / kDeg), 4).kv("alt", s.target.alt / kDeg, 4);
    w.kv("dAz", s.target.dAz / kDeg, 4).kv("dAlt", s.target.dAlt / kDeg, 4);
    w.kv("dist", s.target.dist / kDeg, 4);
    w.kvBool("inField", s.target.inField);
    w.kvBool("reachable", s.target.reachable);
    w.endObject();
  } else {
    w.null();
  }
  w.endObject();

  // Alignment summary.
  model::PointingModel pm = mount_.pointingModel();
  w.key("align").beginObject();
  w.kvBool("aligned", pm.aligned);
  w.kvInt("points", pm.points);
  w.kv("rms", pm.rms / kArcmin, 2);
  w.kvBool("sameSpot", alignment_.hasSavedSpot());
  w.kvBool("calibrated", !pm.mech.isZero());
  w.endObject();

  // Environment.
  w.key("env").beginObject();
  numOrNull(w, "mirror", sen.mirrorC, 1);
  numOrNull(w, "air", sen.airC, 1);
  numOrNull(w, "rh", sen.rh, 0);
  numOrNull(w, "dew", sen.thermal.dewC, 1);
  numOrNull(w, "delta", sen.thermal.delta, 1);
  w.kv("fan", sen.thermal.fan, 2);
  w.kv("fanMode", hw::autoModeName(cfg.thermal.fanMode));
  w.kv("fanReason", sen.thermal.fanReason);
  w.kvBool("fanPaused", sen.fanPaused);
  w.kv("heater", sen.thermal.heater, 2);
  w.kv("heaterMode", hw::autoModeName(cfg.thermal.heaterMode));
  numOrNull(w, "eta", sen.thermal.coolEtaMin, 0);
  w.kvBool("dewRisk", sen.thermal.dewRisk);
  w.endObject();

  w.key("power").beginObject();
  numOrNull(w, "v", sen.power.volts, 2);
  w.kvInt("pct", sen.power.percent);
  w.kv("src", sen.power.source);
  numOrNull(w, "eta", sen.power.etaMin, 0);
  w.kvInt("level", sen.power.level);
  w.endObject();

  w.key("leds").beginObject().kvBool("radar", radarRequested_.load()).kv("mode", cfg.radar).endObject();
  w.kv("field", cfg.fieldRadiusDeg(), 3);

  // Motor test (setup wizard).
  if (motorTestActive_.load() || motorTest_.done) {
    w.key("test").beginObject().kvBool("running", motorTestActive_.load()).kvBool("done", motorTest_.done);
    w.kvInt("axis", motorTest_.axis).endObject();
  }

  // Alerts: mount alerts plus power, dew and setup hints.
  w.key("alerts").beginArray();
  for (const auto& al : s.alerts) {
    w.beginObject().kv("code", al.code).kv("text", al.text).kvInt("level", al.level).endObject();
  }
  if (sen.power.level == 2) {
    w.beginObject().kv("code", "BATTERY_CRITICAL")
        .kv("text", "Battery almost empty: park the telescope now. Heater and fan are off.").kvInt("level", 2).endObject();
  } else if (sen.power.level == 1) {
    w.beginObject().kv("code", "BATTERY_LOW").kv("text", "Battery low.").kvInt("level", 1).endObject();
  }
  if (sen.thermal.dewRisk) {
    w.beginObject().kv("code", "DEW").kv("text", "Dew is likely soon: the air is close to its dew point.")
        .kvInt("level", 0).endObject();
  }
  if (!s.timeValid) {
    w.beginObject().kv("code", "NO_TIME").kv("text", "Date and time are not set.").kvInt("level", 1).endObject();
  }
  w.endArray();

  int64_t now = hal_.monoUs();
  w.key("sys").beginObject().kv("up", static_cast<double>(now - bootUs_) * 1e-6, 0);
  w.kv("fw", kFirmwareVersion).kvBool("ota", otaActive_).endObject();
  w.endObject();
  return out;
}

}  // namespace dob::app
