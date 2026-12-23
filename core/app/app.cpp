#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dob::app {

namespace {
constexpr int kLogLines = 80;

double pressureForElevation(double elevM) {
  return 1013.25 * std::pow(std::max(0.0, 1.0 - 2.25577e-5 * elevM), 5.25588);
}
}  // namespace

bool validUserKey(const std::string& k) {
  if (k.empty() || k.size() > 12) return false;
  for (char c : k)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  return true;
}

App::App(Hal& hal) : hal_(hal), mount_(time_), alignment_(mount_) {}

// ---------------------------------------------------------------- settings

motion::MountConfig App::mountConfigFrom(const Settings& s) const {
  motion::MountConfig c;
  for (int i = 0; i < 2; i++) {
    const AxisSettings& a = s.axis[i];
    motion::AxisConfig& x = c.axis[i];
    x.stepsPerRad = a.stepsPerDeg() / kDeg;
    x.motorReverse = a.motorReverse;
    x.maxRate = a.maxSpeed * kDeg;
    x.accel = a.accel * kDeg;
    x.wrap = (i == 0);
    x.sensor = a.encoder;
    x.needsHome = (i == 1);  // azimuth has no natural zero: the alignment finds it
    if (a.limits) {
      x.limitMin = a.limitMin * kDeg;
      x.limitMax = a.limitMax * kDeg;
    } else {
      x.limitMin = -1e9;
      x.limitMax = 1e9;
    }
  }
  c.parkAlt = s.parkAlt * kDeg;
  c.parkKeepAz = s.parkKeepAz;
  c.parkAz = s.parkAz * kDeg;
  c.horizonAlt = s.horizonAlt * kDeg;
  c.guideRate = s.guideRate;
  double maxRate = std::min(s.axis[0].maxSpeed, s.axis[1].maxSpeed) * kDeg;
  for (int k = 0; k < 4; k++) {
    double r = s.jog[k] > 0 ? s.jog[k] * kSiderealRate : maxRate;
    c.jogRates[k] = std::min(r, maxRate);
  }
  c.fieldRadius = s.fieldRadiusDeg() * kDeg;
  return c;
}

hw::EncoderCalib App::encoderCalibFrom(const Settings& s, int i) const {
  hw::EncoderCalib c;
  c.reverse = s.axis[i].encReverse;
  c.zero = wrap2Pi(s.axis[i].encZero * kDeg);
  c.wrapAxis = (i == 0);
  for (double v : s.axis[i].harmCos) c.harmCos.push_back(v * kDeg);
  for (double v : s.axis[i].harmSin) c.harmSin.push_back(v * kDeg);
  return c;
}

void App::applySettingsLocked() {
  mount_.configure(mountConfigFrom(settings_));
  astro::Site site = mount_.site();
  site.lat = settings_.lat * kDeg;
  site.lon = settings_.lon * kDeg;
  site.elevM = settings_.elev;
  site.pressHpa = pressureForElevation(settings_.elev);
  mount_.setSite(site);
  {
    std::lock_guard<std::mutex> lk(calibMu_);
    for (int i = 0; i < 2; i++) pendingCalib_[i] = encoderCalibFrom(settings_, i);
    encCalibVersion_++;
  }
  {
    std::lock_guard<std::mutex> lk(auxMu_);
    thermal_.configure(settings_.thermal);
    power_.configure(settings_.power);
  }
  hal_.pwmFrequency(0, settings_.thermal.fanOnOff ? 1000.0f : 25000.0f);
  hal_.pwmFrequency(1, 100.0f);
  driversDirty_ = true;
}

Settings App::settings() const {
  std::lock_guard<std::mutex> lk(settingsMu_);
  return settings_;
}

void App::markSettingsDirty() {
  settingsDirty_ = true;
  settingsDirtyAtUs_ = hal_.monoUs();
}

void App::saveSettingsLocked() {
  std::string s = toJson(settings_, true).dump();
  if (!hal_.storeSet("settings", s)) log("could not save settings");
  settingsDirty_ = false;
}

bool App::applySettingsPatch(const json::Value& patch, std::string& warnings) {
  WifiConfig wifi;
  bool wifiChanged = false;
  bool lost[2] = {false, false}, sensorChanged = false;
  {
    std::lock_guard<std::mutex> lk(settingsMu_);
    Settings before = settings_;
    if (!applyJson(settings_, patch, warnings)) return false;
    applySettingsLocked();
    for (int i = 0; i < 2; i++) {
      const AxisSettings &a = settings_.axis[i], &b = before.axis[i];
      if (a.encoder != b.encoder) sensorChanged = true;
      // Steps counted with another scale or direction say nothing about where the axis is.
      if (!a.encoder && (a.stepsPerDeg() != b.stepsPerDeg() || a.motorReverse != b.motorReverse)) lost[i] = true;
    }
    markSettingsDirty();
    auto netKey = [](const Settings& s) {
      std::string k = s.apSsid + "|" + s.apPass + "|" + std::to_string(s.apChannel) + "|" + (s.apAlways ? "1" : "0") +
                      "|" + s.hostname;
      for (const auto& n : s.sta) k += "|" + n.ssid + "|" + n.pass;
      return k;
    };
    wifiChanged = netKey(before) != netKey(settings_);
    if (wifiChanged) {
      wifi.apSsid = settings_.apSsid;
      wifi.apPass = settings_.apPass;
      wifi.apChannel = settings_.apChannel;
      wifi.apAlways = settings_.apAlways;
      wifi.hostname = settings_.hostname;
      for (const auto& n : settings_.sta) wifi.sta.push_back({n.ssid, n.pass});
    }
  }
  if (wifiChanged) hal_.wifiApply(wifi);
  for (int i = 0; i < 2; i++)
    if (lost[i]) mount_.losePosition(i);
  if (sensorChanged) {  // the axis angles changed meaning
    mount_.stop();
    alignment_.clearSession();
  }
  return true;
}

// ---------------------------------------------------------------- start-up

void App::begin() {
  bootUs_ = hal_.monoUs();
  SysInfo si = hal_.sysInfo();
  WifiConfig wifi;
  {
    std::lock_guard<std::mutex> lk(settingsMu_);
    initDefaults(settings_);
    std::string s, warn;
    if (hal_.storeGet("settings", s)) {
      std::string err;
      json::Value j = json::Value::parse(s, &err);
      if (err.empty()) {
        applyJson(settings_, j, warn);
      } else {
        log("stored settings unreadable (%s); using defaults", err.c_str());
      }
    }
    if (settings_.apSsid.empty()) {
      std::string mac = si.mac.size() >= 4 ? si.mac.substr(si.mac.size() - 4) : "0000";
      settings_.apSsid = "Rockerstep-" + mac;
      markSettingsDirty();
    }
    applySettingsLocked();
    wifi.apSsid = settings_.apSsid;
    wifi.apPass = settings_.apPass;
    wifi.apChannel = settings_.apChannel;
    wifi.apAlways = settings_.apAlways;
    wifi.hostname = settings_.hostname;
    for (const auto& n : settings_.sta) wifi.sta.push_back({n.ssid, n.pass});
  }
  std::string a;
  if (hal_.storeGet("align", a)) {
    std::string err;
    json::Value j = json::Value::parse(a, &err);
    if (err.empty()) alignment_.loadJson(j);
  }
  alignment_.clearDirty();
  hal_.wifiApply(wifi);
  log("Rockerstep %s started (%s)", kFirmwareVersion, si.resetReason.c_str());
}

// ---------------------------------------------------------------- fast loop

void App::motionTick() {
  int64_t now = hal_.monoUs();
  uint32_t v = encCalibVersion_.load();
  if (v != encCalibSeen_) {
    std::lock_guard<std::mutex> lk(calibMu_);
    for (int i = 0; i < 2; i++) enc_[i].setCalib(pendingCalib_[i]);
    encCalibSeen_ = v;
  }
  double enc[2];
  bool ok[2];
  int64_t steps[2];
  for (int i = 0; i < 2; i++) {
    uint8_t tx[6], rx[6];
    hw::mt6835::buildAngleRequest(tx);
    hw::mt6835::Reading r;
    if (hal_.encoderTransfer(i, tx, rx, 6)) r = hw::mt6835::decodeAngle(rx);
    enc_[i].update(r);
    enc[i] = enc_[i].angle();
    ok[i] = enc_[i].ok();
    steps[i] = hal_.stepperPosition(i);
  }
  double rates[2];
  mount_.motionTick(now, enc, ok, steps, rates);
  // Without a sensor the wizard's motor moves run on the step count.
  for (int i = 0; i < 2; i++) {
    motion::AxisStatus a = mount_.axisStatus(i);
    if (a.sensor) continue;
    enc[i] = a.est;
    ok[i] = true;
  }

  if (rangeActive_.load(std::memory_order_acquire)) {
    std::lock_guard<std::mutex> lk(rangeMu_);
    if (range_.active && ok[0] && ok[1]) {
      for (int i = 0; i < 2; i++) {
        if (!range_.have) range_.min[i] = range_.max[i] = enc[i];
        range_.min[i] = std::min(range_.min[i], enc[i]);
        range_.max[i] = std::max(range_.max[i], enc[i]);
      }
      range_.have = true;
    }
  }

  if (motorTestActive_.load(std::memory_order_acquire)) {
    std::lock_guard<std::mutex> lk(testMu_);
    MotorTest& t = motorTest_;
    if (t.active) {
      int ax = t.axis;
      int64_t moved = steps[ax] - t.startSteps;
      int64_t remaining = std::llabs(t.steps) - std::llabs(moved);
      double elapsed = static_cast<double>(now - t.startUs) * 1e-6;
      const double acc = 2000.0;  // steps/s^2
      double encMoved = std::fabs(enc[ax] - t.startEnc);
      const char* why = nullptr;
      if (t.stopRequested) why = "stopped";
      else if (!ok[ax]) why = "encoder";
      else if (elapsed > 120.0) why = "timeout";
      else if (t.guard && (enc[ax] < t.guardMin || enc[ax] > t.guardMax)) why = "limit";
      else if (encMoved > 1.5 * t.expectedRad + 2.0 * kDeg) why = "runaway";
      if (why) t.stopReason = why;
      if (remaining <= 0 || why) {
        t.active = false;
        t.stepsDelta = moved;
        t.startUs = now;  // settling timer
        rates[ax] = 0;
      } else {
        double vmax = std::min(std::fabs(t.rate), std::min(acc * elapsed + 50.0, std::sqrt(2.0 * acc * remaining) + 20.0));
        rates[ax] = t.steps > 0 ? vmax : -vmax;
      }
      rates[1 - ax] = 0;
    } else if (!t.done) {
      rates[0] = rates[1] = 0;
      if (now - t.startUs > 500000) {
        t.encDelta = enc[t.axis] - t.startEnc;
        t.done = true;
        motorTestActive_.store(false, std::memory_order_release);
      }
    }
  }
  hal_.stepperSetRate(0, rates[0]);
  hal_.stepperSetRate(1, rates[1]);
}

void App::plannerTick() { mount_.plannerTick(hal_.monoUs()); }

// ---------------------------------------------------------------- slow loop

void App::writeDrivers(int64_t now, bool force) {
  motion::MountSnapshot snap = mount_.snapshot();
  bool slew[2];
  for (int i = 0; i < 2; i++) slew[i] = std::fabs(snap.axes[i].rateCmd) > 0.3 * kDeg;
  if (motorTestActive_.load()) slew[motorTest_.axis] = true;
  // A freed axis gets no current, so it turns by hand. (The enable line is shared by both motors.)
  bool off[2];
  for (int i = 0; i < 2; i++) off[i] = (snap.axisFreeUser[i] || snap.axisSlipLatched[i]) && !motorTestActive_.load();
  bool changed = slew[0] != slewCurrent_[0] || slew[1] != slewCurrent_[1];
  bool full = force || driversDirty_ || off[0] != driverOff_[0] || off[1] != driverOff_[1] || now - lastDriverUs_ >= 1000000;
  if (!full && !changed) return;
  Settings s = settings();
  uint8_t dg[8];
  for (int i = 0; i < 2; i++) {
    hw::tmc2209::DriverConfig dc = driverConfig(s, i);
    dc.off = off[i];
    auto regs = hw::tmc2209::registers(dc, slew[i]);
    for (const auto& r : regs) {
      if (!full && r.first != hw::tmc2209::kIHOLD_IRUN) continue;
      hw::tmc2209::writeDatagram(dc.address, r.first, r.second, dg);
      hal_.tmcWrite(dg, 8);
    }
  }
  if (full) {
    // Spare drivers (Z = address 0, E0 = address 2): no current at standstill.
    for (uint8_t addr : {static_cast<uint8_t>(0), static_cast<uint8_t>(2)}) {
      const std::pair<uint8_t, uint32_t> regs[] = {{hw::tmc2209::kGCONF, (1u << 6) | (1u << 7) | (1u << 8)},
                                                   {hw::tmc2209::kIHOLD_IRUN, 0u},
                                                   {hw::tmc2209::kPWMCONF, 0xC11D0024u}};
      for (const auto& r : regs) {
        hw::tmc2209::writeDatagram(addr, r.first, r.second, dg);
        hal_.tmcWrite(dg, 8);
      }
    }
    lastDriverUs_ = now;
    driversDirty_ = false;
    driversConfigured_ = true;
  }
  slewCurrent_[0] = slew[0];
  slewCurrent_[1] = slew[1];
  driverOff_[0] = off[0];
  driverOff_[1] = off[1];
}

void App::sensorsTick(int64_t now) {
  Settings s = settings();
  bool doThermal = false;
  double mirrorRaw = NAN, batt = NAN;
  if (now - lastNtcUs_ >= 1000000) {
    lastNtcUs_ = now;
    mirrorRaw = hw::ntcTempC(s.ntc, hal_.adcVolts(0));
    batt = hw::batteryVolts(s.divider, hal_.adcVolts(1));
    doThermal = true;
  }
  bool airRead = false;
  hw::am2302::Reading air;
  if (now - lastAirUs_ >= 3000000) {
    lastAirUs_ = now;
    uint8_t levels[128];
    uint16_t durs[128];
    int n = hal_.am2302Read(levels, durs, 128);
    if (n > 0) {
      air = hw::am2302::decode(levels, durs, n);
    } else {
      air.error = "no response";
    }
    airRead = true;
  }
  astro::Site siteUpdate;
  bool updateSite = false;
  {
    std::lock_guard<std::mutex> lk(auxMu_);
    SensorState& st = sensors_;
    if (airRead) {
      if (air.ok) {
        st.airC = air.tempC;
        st.rh = air.humidity;
        st.airAtUs = now;
        st.airError.clear();
      } else {
        st.airError = air.error;
      }
    }
    if (st.airAtUs && now - st.airAtUs > 30000000) {
      st.airC = NAN;
      st.rh = NAN;
    }
    if (!doThermal) return;
    st.mirrorRawC = mirrorRaw;
    st.mirrorC = std::isfinite(mirrorRaw) ? mirrorRaw + s.mirrorOffset : NAN;
    st.batteryV = batt;
    double nowS = static_cast<double>(now - bootUs_) * 1e-6;
    st.power = power_.update(batt, nowS);
    st.fanPaused = st.fanPauseUntilUs > now;
    hw::ThermalInputs in;
    in.nowS = nowS;
    in.mirrorC = st.mirrorC;
    in.airC = st.airC;
    in.rh = st.rh;
    in.fanPaused = st.fanPaused;
    in.powerCritical = st.power.level >= 2;
    st.thermal = thermal_.update(in);
    hal_.pwmSet(0, st.thermal.fan);
    hal_.pwmSet(1, st.thermal.heater);
    if (std::isfinite(st.airC) && std::fabs(st.airC - siteTempApplied_) > 1.0) {
      siteTempApplied_ = st.airC;
      updateSite = true;
    }
  }
  if (updateSite) {
    siteUpdate = mount_.site();
    siteUpdate.tempC = siteTempApplied_;
    mount_.setSite(siteUpdate);
  }
}

void App::switchesTick() {
  Settings s = settings();
  for (int i = 0; i < 2; i++) {
    if (!s.axis[i].switchEnabled) {
      if (switchState_[i] != 1) {
        mount_.setDriveSwitch(i, true);
        switchState_[i] = 1;
      }
      continue;
    }
    int lvl = hal_.switchInput(i);
    if (lvl < 0) continue;
    int engaged = ((lvl == 0) == s.axis[i].switchEngagedLow) ? 1 : 0;
    if (engaged == switchState_[i]) {
      switchCount_[i] = 0;
      continue;
    }
    if (++switchCount_[i] >= 3) {
      switchState_[i] = engaged;
      switchCount_[i] = 0;
      mount_.setDriveSwitch(i, engaged == 1);
      log("%s drive %s (switch)", i == 0 ? "azimuth" : "altitude", engaged ? "engaged" : "free");
    }
  }
}

void App::ledsTick(int64_t now, const motion::MountSnapshot& snap) {
  Settings s = settings();
  bool want = false;
  if (s.radar == "always") {
    want = true;
  } else if (s.radar == "auto") {
    want = radarRequested_.load();
    if (want && now - radarRequestedAtUs_ > 15LL * 60 * 1000000) {
      radarRequested_ = false;
      want = false;
    }
  }
  hw::RadarInput in;
  in.show = want && snap.target.set && snap.aligned && snap.timeValid;
  in.dAz = snap.target.dAz / kDeg;
  in.dAlt = snap.target.dAlt / kDeg;
  in.alt = snap.pointing.alt / kDeg;
  in.dist = snap.target.dist / kDeg;
  in.fieldRadius = s.fieldRadiusDeg();
  in.nowMs = static_cast<uint32_t>(now / 1000);
  in.test = ledTestUntilUs_ > now;
  std::vector<uint8_t> buf(static_cast<size_t>(hw::kMatrixLeds + 32) * 3);
  int n = hw::renderRadar(in, s.leds, buf.data(), hw::kMatrixLeds + 32);
  buf.resize(static_cast<size_t>(n) * 3);
  if (buf != lastLeds_ || now - lastLedsUs_ > 2000000) {
    hal_.ledsShow(buf.data(), n);
    lastLeds_ = buf;
    lastLedsUs_ = now;
  }
}

void App::persistTick(int64_t now) {
  {
    std::lock_guard<std::mutex> lk(settingsMu_);
    if (settingsDirty_ && now - settingsDirtyAtUs_ > 2000000) saveSettingsLocked();
  }
  if (alignment_.dirty() && now - lastAlignSaveUs_ > 2000000) {
    lastAlignSaveUs_ = now;
    if (hal_.storeSet("align", alignment_.persistJson().dump())) alignment_.clearDirty();
  }
}

void App::auxTick() {
  int64_t now = hal_.monoUs();
  if (mount_.takePositionLost()) alignment_.clearSession();
  motion::MountSnapshot snap = mount_.snapshot();
  writeDrivers(now, false);
  // Parked motors rest, except where steps are counted: a motor without current may settle a few steps away.
  const bool counting = !snap.axes[0].sensor || !snap.axes[1].sensor;
  hal_.motorsEnable(driversConfigured_ && !(driverOff_[0] && driverOff_[1]) &&
                    (snap.state != motion::MountState::Parked || counting || motorTestActive_.load()));
  sensorsTick(now);
  switchesTick();
  ledsTick(now, snap);
  persistTick(now);

  if (now - lastTelemetryUs_ >= 100000) {
    lastTelemetryUs_ = now;
    TelemetrySample t;
    t.t = static_cast<float>((now - bootUs_) * 1e-6);
    for (int i = 0; i < 2; i++) {
      t.err[i] = static_cast<float>(snap.axes[i].err / kArcsec);
      t.rate[i] = static_cast<float>(snap.axes[i].rateCmd / kDeg);
      t.enc[i] = static_cast<float>(snap.axes[i].enc / kDeg);
    }
    std::lock_guard<std::mutex> lk(telMu_);
    telemetry_.push_back(t);
    while (telemetry_.size() > 600) telemetry_.pop_front();
  }

  if (now - lastNtpUs_ > 600000000LL || (!time_.valid() && now - lastNtpUs_ > 10000000)) {
    int64_t utc;
    if (hal_.ntpTime(utc)) {
      lastNtpUs_ = now;
      if (!time_.valid() || time_.source() != astro::TimeSource::Phone) {
        time_.set(utc, hal_.monoUs(), astro::TimeSource::Ntp);
        log("time set from the internet");
      }
    } else if (!time_.valid()) {
      lastNtpUs_ = now;
    }
  }
  // A new firmware confirms itself (no rollback) once it has run for 30 s AND the web interface has talked
  // to it, so an update with broken networking goes back to the old version at the next restart.
  if (!markedValid_ && now - bootUs_ > 30000000 && clientServed_.load()) {
    hal_.otaMarkValid();
    markedValid_ = true;
  }
  if (rebootAtUs_ && now > rebootAtUs_) {
    {
      std::lock_guard<std::mutex> lk(settingsMu_);
      if (settingsDirty_) saveSettingsLocked();
    }
    if (alignment_.dirty()) hal_.storeSet("align", alignment_.persistJson().dump());
    hal_.reboot();
    rebootAtUs_ = 0;
  }
}

// ---------------------------------------------------------------- protocol helpers

void App::setTimeFromClient(int64_t utcUs, astro::TimeSource src) {
  int64_t mono = hal_.monoUs();
  if (time_.valid()) {
    int64_t diff = std::llabs(time_.utc(mono) - utcUs);
    // Keep a phone/NTP time unless the other source disagrees by more than a minute.
    bool strongNow = time_.source() == astro::TimeSource::Phone || time_.source() == astro::TimeSource::Ntp;
    bool weakNew = src == astro::TimeSource::Lx200 || src == astro::TimeSource::Alpaca;
    if (strongNow && weakNew && diff < 60000000) return;
    if (diff < 200000 && src == time_.source()) return;
  }
  time_.set(utcUs, mono, src);
  log("time set by %s", astro::timeSourceName(src));
}

void App::setSiteFromClient(double latDeg, double lonDeg, double elevM, bool haveElev) {
  json::Value patch = json::Value::object();
  json::Value site = json::Value::object();
  site.set("lat", latDeg);
  site.set("lon", lonDeg);
  if (haveElev) site.set("elev", elevM);
  patch.set("site", site);
  std::string w;
  applySettingsPatch(patch, w);
}

motion::Err App::syncJ2000(double raJ, double decJ, const std::string& name) {
  if (!time_.valid()) return motion::Err::NoTime;
  return alignment_.addPoint(-1, utcNow(), raJ, decJ, 0, 0, name);
}

motion::Err App::syncApparent(double raApp, double decApp, const std::string& name) {
  if (!time_.valid()) return motion::Err::NoTime;
  astro::Frame f = astro::makeFrame(mount_.site(), utcNow());
  double raJ, decJ;
  astro::apparentToJ2000(f, raApp, decApp, raJ, decJ);
  return syncJ2000(raJ, decJ, name);
}

// ---------------------------------------------------------------- OTA, backup, logs

bool App::otaBegin(size_t size, std::string& err) {
  if (otaActive_) hal_.otaAbort();
  // Flash writes pause the motion loop for up to ~50 ms at a time: stop moving first.
  mount_.stop();
  otaActive_ = hal_.otaBegin(size, err);
  otaReceived_ = 0;
  if (otaActive_) log("firmware update started (%u bytes)", static_cast<unsigned>(size));
  return otaActive_;
}

bool App::otaWrite(const uint8_t* d, size_t n, std::string& err) {
  if (!otaActive_) {
    err = "no update in progress";
    return false;
  }
  if (!hal_.otaWrite(d, n, err)) {
    hal_.otaAbort();
    otaActive_ = false;
    return false;
  }
  otaReceived_ += n;
  return true;
}

bool App::otaEnd(std::string& err) {
  if (!otaActive_) {
    err = "no update in progress";
    return false;
  }
  otaActive_ = false;
  if (!hal_.otaEnd(err)) {
    log("firmware update failed: %s", err.c_str());
    return false;
  }
  log("firmware update written (%u bytes); restarting", static_cast<unsigned>(otaReceived_));
  rebootAtUs_ = hal_.monoUs() + 1500000;
  return true;
}

void App::otaAbort() {
  if (otaActive_) hal_.otaAbort();
  otaActive_ = false;
}

std::string App::exportSettings() {
  json::Value r = json::Value::object();
  r.set("rockerstep", 1);
  r.set("version", kFirmwareVersion);
  {
    std::lock_guard<std::mutex> lk(settingsMu_);
    r.set("settings", toJson(settings_, true));
  }
  r.set("align", alignment_.persistJson());
  json::Value user = json::Value::object();
  std::string idx;
  if (hal_.storeGet("u__index", idx)) {
    json::Value keys = json::Value::parse(idx);
    for (size_t i = 0; i < keys.size(); i++) {
      std::string k = keys.at(i).asStr(), v;
      if (validUserKey(k) && hal_.storeGet(("u_" + k).c_str(), v)) user.set(k, json::Value::parse(v));
    }
  }
  r.set("user", user);
  return r.dump();
}

bool App::importSettings(const std::string& text, std::string& err) {
  json::Value j = json::Value::parse(text, &err);
  if (!err.empty()) return false;
  if (j["rockerstep"].asInt() != 1 || !j["settings"].isObject()) {
    err = "not a telescope settings file";
    return false;
  }
  {
    std::lock_guard<std::mutex> lk(settingsMu_);
    Settings s;
    initDefaults(s);
    std::string warn;
    if (!applyJson(s, j["settings"], warn)) {
      err = warn;
      return false;
    }
    if (s.apSsid.empty()) s.apSsid = settings_.apSsid;
    settings_ = s;
    applySettingsLocked();
    saveSettingsLocked();
  }
  if (j["align"].isObject()) {
    alignment_.loadJson(j["align"]);
    hal_.storeSet("align", alignment_.persistJson().dump());
    alignment_.clearDirty();
  }
  const json::Value& user = j["user"];
  if (user.isObject()) {
    json::Value keys = json::Value::array();
    for (const auto& kv : user.items()) {
      if (!validUserKey(kv.first)) continue;
      std::string v = kv.second.dump();
      if (v.size() > kUserValueMax) continue;
      hal_.storeSet(("u_" + kv.first).c_str(), v);
      keys.push(kv.first);
    }
    hal_.storeSet("u__index", keys.dump());
  }
  log("settings restored from a backup file");
  rebootAtUs_ = hal_.monoUs() + 1500000;  // restart so the network settings apply cleanly
  return true;
}

void App::log(const char* f, ...) {
  char buf[200];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  double t = static_cast<double>(hal_.monoUs() - bootUs_) * 1e-6;
  char line[240];
  std::snprintf(line, sizeof(line), "%9.1f %s", t, buf);
  std::lock_guard<std::mutex> lk(logMu_);
  logLines_.emplace_back(line);
  while (logLines_.size() > kLogLines) logLines_.pop_front();
}

std::string App::logText() const {
  std::lock_guard<std::mutex> lk(logMu_);
  std::string out;
  for (const auto& l : logLines_) {
    out += l;
    out += '\n';
  }
  return out;
}

std::string App::telemetryCsv() const {
  std::lock_guard<std::mutex> lk(telMu_);
  std::string out = "t_s,az_err_arcsec,alt_err_arcsec,az_rate_dps,alt_rate_dps,az_enc_deg,alt_enc_deg\n";
  char buf[160];
  for (const auto& t : telemetry_) {
    std::snprintf(buf, sizeof(buf), "%.1f,%.2f,%.2f,%.5f,%.5f,%.5f,%.5f\n", t.t, t.err[0], t.err[1], t.rate[0], t.rate[1],
                  t.enc[0], t.enc[1]);
    out += buf;
  }
  return out;
}

json::Value App::diagnostics() {
  json::Value r = json::Value::object();
  json::Value encs = json::Value::array();
  for (int i = 0; i < 2; i++) {
    json::Value e = json::Value::object();
    e.set("ok", enc_[i].ok());
    e.set("fitted", mount_.axisStatus(i).sensor);
    e.set("raw", enc_[i].rawAngle() / kDeg);
    e.set("angle", enc_[i].angle() / kDeg);
    e.set("reads", static_cast<double>(enc_[i].reads()));
    e.set("crcErrors", static_cast<double>(enc_[i].crcErrors()));
    e.set("badStatus", static_cast<double>(enc_[i].badStatus()));
    uint8_t st = enc_[i].lastStatus();
    std::string flags;
    if (st & hw::mt6835::kStatusWeakField) flags += "weak magnet ";
    if (st & hw::mt6835::kStatusUnderVolt) flags += "low supply ";
    if (st & hw::mt6835::kStatusOverspeed) flags += "overspeed ";
    e.set("flags", flags);
    encs.push(e);
  }
  r.set("encoders", encs);
  Settings s = settings();
  json::Value drv = json::Value::array();
  for (int i = 0; i < 2; i++) {
    auto c = hw::tmc2209::computeCurrents(driverConfig(s, i));
    json::Value d = json::Value::object();
    d.set("address", driverConfig(s, i).address);
    d.set("runMa", c.runMa);
    d.set("holdMa", c.holdMa);
    d.set("slewMa", c.slewMa);
    d.set("vsense", c.vsense);
    d.set("microsteps", s.axis[i].microsteps);
    d.set("stepsPerDeg", s.axis[i].stepsPerDeg());
    drv.push(d);
  }
  r.set("drivers", drv);
  r.set("driversConfigured", driversConfigured_);
  {
    std::lock_guard<std::mutex> lk(auxMu_);
    json::Value sen = json::Value::object();
    sen.set("mirrorC", sensors_.mirrorC);
    sen.set("mirrorRawC", sensors_.mirrorRawC);
    sen.set("airC", sensors_.airC);
    sen.set("rh", sensors_.rh);
    sen.set("airError", sensors_.airError);
    sen.set("batteryV", sensors_.batteryV);
    r.set("sensors", sen);
  }
  SysInfo si = hal_.sysInfo();
  json::Value sys = json::Value::object();
  sys.set("fw", si.fwVersion);
  sys.set("build", si.buildDate);
  sys.set("idf", si.idfVersion);
  sys.set("chip", si.chip);
  sys.set("reset", si.resetReason);
  sys.set("heapFree", static_cast<double>(si.heapFree));
  sys.set("heapMin", static_cast<double>(si.heapMin));
  sys.set("heapLargest", static_cast<double>(si.heapLargest));
  sys.set("uptime", static_cast<double>(si.uptimeUs) / 1e6);
  sys.set("simulator", si.simulator);
  sys.set("partition", si.partition);
  sys.set("otaPendingVerify", si.otaPendingVerify);
  r.set("sys", sys);
  WifiStatus w = hal_.wifiStatus();
  json::Value net = json::Value::object();
  net.set("mode", w.mode);
  net.set("apSsid", w.apSsid);
  net.set("apIp", w.apIp);
  net.set("apClients", w.apClients);
  net.set("staConnected", w.staConnected);
  net.set("staSsid", w.staSsid);
  net.set("staIp", w.staIp);
  net.set("staRssi", w.staRssi);
  r.set("net", net);
  return r;
}

RpcResult App::startMotorTest(int axis, double deg, double speed, int clientId, int64_t now) {
  const motion::AxisStatus as = mount_.axisStatus(axis);
  if (as.sensor && !enc_[axis].ok()) return RpcResult::err("NO_ENCODER", motion::errText(motion::Err::NoEncoder));
  if (!as.homed) return RpcResult::err("NO_LEVEL", motion::errText(motion::Err::NoLevel));
  if (motorTestActive_.load()) return RpcResult::err("BUSY", "A motor is still moving. Wait for it, or press Stop.");
  Settings s = settings();
  const AxisSettings& ax = s.axis[axis];
  double pos = as.sensor ? enc_[axis].angle() : as.est;
  MotorTest t;
  t.sensor = as.sensor;
  if (axis == 1) {
    // The tube must never be driven into the ground board or past the zenith: altitude moves need the
    // measured safe range, may not end outside it, and stop at once if the encoder leaves it (also when
    // the motor turns the wrong way round). Without a sensor the range is the one in the settings, counted
    // from where the tube was set level.
    if (!ax.limits || (as.sensor && !ax.rangeMeasured)) return RpcResult::err("NO_LIMITS", "Measure the safe altitude range first.");
    double lo = ax.limitMin * kDeg, hi = ax.limitMax * kDeg;
    if (pos < lo || pos > hi)
      return RpcResult::err("OUT_OF_LIMITS", as.sensor ? "Move the tube by hand into the safe range first."
                                                       : "The tube is outside the safe range. Level it by hand and set level again.");
    double end = pos + deg * kDeg;
    if (end < lo || end > hi)
      return RpcResult::err("OUT_OF_LIMITS",
                            deg > 0 ? "Not enough room above: lower the tube first." : "Not enough room below: raise the tube first.");
    t.guard = true;
    t.guardMin = lo;
    t.guardMax = hi;
  }
  mount_.stop();
  std::lock_guard<std::mutex> lk(testMu_);
  t.active = true;
  t.axis = axis;
  // `deg` is in axis degrees with the current motor-direction setting; if that setting is wrong the axis
  // moves the other way, which the result reports (and the altitude guard catches).
  t.steps = static_cast<int64_t>(std::llround(deg * ax.stepsPerDeg())) * (ax.motorReverse ? -1 : 1);
  t.rate = speed * ax.stepsPerDeg();
  t.startSteps = hal_.stepperPosition(axis);
  t.startEnc = pos;
  t.startUs = now;
  t.expectedRad = std::fabs(deg) * kDeg;
  t.clientId = clientId;
  motorTest_ = t;
  motorTestActive_ = true;
  json::Value r = json::Value::object();
  r.set("steps", static_cast<double>(t.steps));
  r.set("speed", speed);
  return RpcResult::okv(r);
}

void App::clientGone(int clientId) {
  if (clientId == jogClient_) {
    mount_.jog(0, 0);
    jogClient_ = -1;
  }
  // A wizard motor move stops when the page that started it goes away.
  std::lock_guard<std::mutex> lk(testMu_);
  if (motorTest_.active && motorTest_.clientId == clientId) motorTest_.stopRequested = true;
}

}  // namespace dob::app
