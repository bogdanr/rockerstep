#include "mount.h"

#include <cmath>

namespace dob::motion {

namespace {
const char* kAxisName[2] = {"AZ", "ALT"};
const char* kAxisWord[2] = {"Azimuth", "Altitude"};
// UT seconds -> sidereal advance.
constexpr double kLstPerSecond = 1.00273781191135448 * kTwoPi / 86400.0;
// Sun safety: no GoTo within this distance of the Sun while it is up; tracking stops closer than kSunStop.
constexpr double kSunAvoid = 15.0 * kDeg;
constexpr double kSunStop = 10.0 * kDeg;
}  // namespace

const char* errCode(Err e) {
  switch (e) {
    case Err::Ok: return "OK";
    case Err::NoTime: return "NO_TIME";
    case Err::NotAligned: return "NOT_ALIGNED";
    case Err::BelowHorizon: return "BELOW_HORIZON";
    case Err::OutOfLimits: return "OUT_OF_LIMITS";
    case Err::Parked: return "PARKED";
    case Err::NoEncoder: return "NO_ENCODER";
    case Err::DriveFree: return "DRIVE_FREE";
    case Err::BadParam: return "BAD_PARAM";
    case Err::NoTarget: return "NO_TARGET";
    case Err::NearSun: return "NEAR_SUN";
    case Err::NoLevel: return "NO_LEVEL";
  }
  return "ERROR";
}

const char* errText(Err e) {
  switch (e) {
    case Err::Ok: return "OK";
    case Err::NoTime: return "The date and time are not set yet. Open the app on your phone, or set them from your planetarium app.";
    case Err::NotAligned: return "Align on a star first.";
    case Err::BelowHorizon: return "That object is below your horizon limit.";
    case Err::OutOfLimits: return "That position is outside the altitude limits of the mount.";
    case Err::Parked: return "The telescope is parked. Unpark it first.";
    case Err::NoEncoder: return "An angle sensor is not answering.";
    case Err::DriveFree: return "A drive is disengaged. Tighten it and tap Drives on, or push the scope by hand.";
    case Err::BadParam: return "Invalid value.";
    case Err::NoTarget: return "Not tracking a target.";
    case Err::NearSun:
      return "That is too close to the Sun. Sunlight through the telescope blinds instantly and can start a fire.";
    case Err::NoLevel: return "Set the tube level first: without an altitude sensor the telescope counts from there.";
  }
  return "Error";
}

const char* stateName(MountState s) {
  switch (s) {
    case MountState::Idle: return "idle";
    case MountState::Slewing: return "slewing";
    case MountState::Tracking: return "tracking";
    case MountState::Jogging: return "jogging";
    case MountState::Parking: return "parking";
    case MountState::Parked: return "parked";
  }
  return "idle";
}

Mount::Mount(astro::TimeKeeper& time) : time_(time) { configure(MountConfig{}); }

void Mount::configure(const MountConfig& c) {
  std::lock_guard<std::mutex> lk(mu_);
  cfg_ = c;
  for (int i = 0; i < 2; i++) cfgShared_[i].store(c.axis[i]);
  if (jogSpeed_ < 0 || jogSpeed_ > 3) jogSpeed_ = 2;
}

MountConfig Mount::config() const {
  std::lock_guard<std::mutex> lk(mu_);
  return cfg_;
}

void Mount::setSite(const astro::Site& s) {
  std::lock_guard<std::mutex> lk(mu_);
  site_ = s;
}

astro::Site Mount::site() const {
  std::lock_guard<std::mutex> lk(mu_);
  return site_;
}

void Mount::setModel(const model::PointingModel& pm) {
  std::lock_guard<std::mutex> lk(mu_);
  pm_ = pm;
  // The new model puts the tracked object at slightly different axis angles. The scope stays where it
  // is (the user may just have centred something and synced) and tracks from the current position.
  if (state_ == MountState::Tracking && gotoKind_ == GotoKind::Sky && haveSky_) retargetCurrentLocked(lastPlannerUs_);
}

model::PointingModel Mount::pointingModel() const {
  std::lock_guard<std::mutex> lk(mu_);
  return pm_;
}

void Mount::motionTick(int64_t nowUs, const double enc[2], const bool encOk[2], const int64_t steps[2],
                       double stepRates[2]) {
  for (int i = 0; i < 2; i++) {
    uint32_t v = cfgShared_[i].version();
    if (v != cfgVersionSeen_[i]) {
      axes_[i].configure(cfgShared_[i].load());
      cfgVersionSeen_[i] = v;
    }
    v = presetShared_[i].version();
    if (v != presetVersionSeen_[i]) {
      AxisPreset p = presetShared_[i].load();
      axes_[i].setPosition(p.angle, p.known);
      presetVersionSeen_[i] = v;
    }
    AxisRef r = refShared_[i].load();
    stepRates[i] = axes_[i].tick(nowUs, enc[i], encOk[i], steps[i], r);
    statusShared_[i].store(axes_[i].status());
  }
}

void Mount::addAlertLocked(const std::string& code, const std::string& text, int level, int64_t nowUs) {
  for (auto& a : alerts_) {
    if (a.code == code) {
      a.text = text;
      a.level = level;
      return;
    }
  }
  alerts_.push_back(Alert{code, text, level, nowUs});
}

void Mount::clearAlertLocked(const std::string& code) {
  for (auto it = alerts_.begin(); it != alerts_.end(); ++it) {
    if (it->code == code) {
      alerts_.erase(it);
      return;
    }
  }
}

bool Mount::targetEncoderLocked(const SkyTarget& t, const astro::Frame& f, double& tAz, double& tAlt,
                                double& altTrue) const {
  double ra, dec, az, alt;
  astro::j2000ToApparent(f, t.raJ, t.decJ, t.pmra, t.pmdec, ra, dec);
  ra = wrap2Pi(ra + t.raOff);
  dec = clampd(dec + t.decOff, -kHalfPi, kHalfPi);
  astro::apparentToHorizon(f, ra, dec, az, alt);
  altTrue = alt;
  model::horizonToEncoder(pm_, az, astro::trueToObserved(alt, site_), tAz, tAlt);
  return true;
}

Pointing Mount::pointingLocked(double tAz, double tAlt, const astro::Frame& f) const {
  Pointing p;
  double az, altObs;
  model::encoderToHorizon(pm_, tAz, tAlt, az, altObs);
  p.az = az;
  p.altObs = altObs;
  p.alt = astro::observedToTrue(altObs, site_);
  astro::horizonToApparent(f, az, p.alt, p.raApp, p.decApp);
  astro::apparentToJ2000(f, p.raApp, p.decApp, p.raJ, p.decJ);
  p.valid = pm_.aligned;
  return p;
}

Pointing Mount::encoderToSky(double tAz, double tAlt, int64_t utcUs) const {
  std::lock_guard<std::mutex> lk(mu_);
  astro::Frame f = astro::makeFrame(site_, utcUs);
  return pointingLocked(tAz, tAlt, f);
}

bool Mount::skyToEncoder(double raJ, double decJ, double pmra, double pmdec, int64_t utcUs, double& tAz, double& tAlt,
                         double* altTrue) const {
  std::lock_guard<std::mutex> lk(mu_);
  astro::Frame f = astro::makeFrame(site_, utcUs);
  SkyTarget t;
  t.raJ = raJ;
  t.decJ = decJ;
  t.pmra = pmra;
  t.pmdec = pmdec;
  double at;
  targetEncoderLocked(t, f, tAz, tAlt, at);
  if (altTrue) *altTrue = at;
  return true;
}

void Mount::retargetCurrentLocked(int64_t nowUs) {
  if (!time_.valid() || !pm_.aligned) {
    state_ = MountState::Idle;
    gotoKind_ = GotoKind::None;
    return;
  }
  AxisStatus a = statusShared_[0].load(), b = statusShared_[1].load();
  astro::Frame f = astro::makeFrame(site_, time_.utc(nowUs));
  Pointing p = pointingLocked(a.est, b.est, f);
  sky_ = SkyTarget{};
  sky_.raJ = p.raJ;
  sky_.decJ = p.decJ;
  sky_.name = pushSky_.name.empty() ? "" : pushSky_.name;
  haveSky_ = true;
  gotoKind_ = GotoKind::Sky;
  state_ = MountState::Tracking;
}

Err Mount::checkReady() const {
  if (state_ == MountState::Parked || state_ == MountState::Parking) return Err::Parked;
  return positionError();
}

Err Mount::positionError() const {
  for (int i = 0; i < 2; i++) {
    AxisStatus s = statusShared_[i].load();
    if (!s.encOk) return Err::NoEncoder;
    if (!s.homed) return Err::NoLevel;
  }
  return Err::Ok;
}

Err Mount::gotoSky(double raJ, double decJ, double pmra, double pmdec, const std::string& name) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!time_.valid()) return Err::NoTime;
  if (!pm_.aligned) return Err::NotAligned;
  Err e = checkReady();
  if (e != Err::Ok) return e;
  for (int i = 0; i < 2; i++)
    if (axisForcedFree(i)) return Err::DriveFree;
  SkyTarget t;
  t.raJ = wrap2Pi(raJ);
  t.decJ = decJ;
  t.pmra = pmra;
  t.pmdec = pmdec;
  t.name = name;
  int64_t now = lastPlannerUs_;
  astro::Frame f = astro::makeFrame(site_, time_.utc(now));
  double tAz, tAlt, altTrue;
  targetEncoderLocked(t, f, tAz, tAlt, altTrue);
  if (altTrue < cfg_.horizonAlt) return Err::BelowHorizon;
  if (tAlt < cfg_.axis[1].limitMin || tAlt > cfg_.axis[1].limitMax) return Err::OutOfLimits;
  double raApp, decApp;
  astro::j2000ToApparent(f, t.raJ, t.decJ, t.pmra, t.pmdec, raApp, decApp);
  if (sunDistanceLocked(f, raApp, decApp) < kSunAvoid) return Err::NearSun;
  sky_ = t;
  haveSky_ = true;
  pushSky_ = t;
  havePushSky_ = true;
  gotoKind_ = GotoKind::Sky;
  state_ = MountState::Slewing;
  tracking_ = true;
  resumeTracking_ = false;
  parkAfter_ = false;
  arriveSinceUs_ = 0;
  slewStartUs_ = now;
  jogAz_ = jogAlt_ = 0;
  clearAlertLocked("GOTO_STOPPED");
  clearAlertLocked("TARGET_SET");
  return Err::Ok;
}

Err Mount::gotoApparent(double raApp, double decApp, const std::string& name) {
  double raJ, decJ;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!time_.valid()) return Err::NoTime;
    astro::Frame f = astro::makeFrame(site_, time_.utc(lastPlannerUs_));
    astro::apparentToJ2000(f, raApp, decApp, raJ, decJ);
  }
  return gotoSky(raJ, decJ, 0, 0, name);
}

Err Mount::gotoEncoder(double tAz, double tAlt) {
  std::lock_guard<std::mutex> lk(mu_);
  if (state_ == MountState::Parked) return Err::Parked;
  for (int i = 0; i < 2; i++) {
    AxisStatus s = statusShared_[i].load();
    if (!s.encOk) return Err::NoEncoder;
    if (!s.homed) return Err::NoLevel;
    if (axisForcedFree(i)) return Err::DriveFree;
  }
  if (tAlt < cfg_.axis[1].limitMin || tAlt > cfg_.axis[1].limitMax) return Err::OutOfLimits;
  AxisStatus a = statusShared_[0].load();
  encGoal_[0] = a.est + wrapPi(tAz - a.est);
  encGoal_[1] = tAlt;
  gotoKind_ = GotoKind::Encoder;
  state_ = MountState::Slewing;
  tracking_ = false;
  resumeTracking_ = false;
  parkAfter_ = false;
  arriveSinceUs_ = 0;
  jogAz_ = jogAlt_ = 0;
  clearAlertLocked("GOTO_STOPPED");
  return Err::Ok;
}

Err Mount::gotoAltAz(double az, double altTrue) {
  double tAz, tAlt;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (altTrue < cfg_.horizonAlt) return Err::BelowHorizon;
    if (time_.valid()) {
      astro::Frame f = astro::makeFrame(site_, time_.utc(lastPlannerUs_));
      double raApp, decApp;
      astro::horizonToApparent(f, az, altTrue, raApp, decApp);
      if (sunDistanceLocked(f, raApp, decApp) < kSunAvoid) return Err::NearSun;
    }
    model::horizonToEncoder(pm_, az, astro::trueToObserved(altTrue, site_), tAz, tAlt);
  }
  return gotoEncoder(tAz, tAlt);
}

Err Mount::setTarget(double raJ, double decJ, double pmra, double pmdec, const std::string& name) {
  std::lock_guard<std::mutex> lk(mu_);
  if (time_.valid()) {  // never guide anyone (push-to, LED radar) toward the Sun either
    astro::Frame f = astro::makeFrame(site_, time_.utc(lastPlannerUs_));
    double raApp, decApp;
    astro::j2000ToApparent(f, wrap2Pi(raJ), decJ, pmra, pmdec, raApp, decApp);
    if (sunDistanceLocked(f, raApp, decApp) < kSunAvoid) return Err::NearSun;
  }
  pushSky_ = SkyTarget{};
  pushSky_.raJ = wrap2Pi(raJ);
  pushSky_.decJ = decJ;
  pushSky_.pmra = pmra;
  pushSky_.pmdec = pmdec;
  pushSky_.name = name;
  havePushSky_ = true;
  if (!time_.valid()) return Err::NoTime;
  if (!pm_.aligned) return Err::NotAligned;
  return Err::Ok;
}

void Mount::clearTarget() {
  std::lock_guard<std::mutex> lk(mu_);
  havePushSky_ = false;
  pushTarget_ = TargetInfo{};
}

void Mount::stop() {
  std::lock_guard<std::mutex> lk(mu_);
  stopLocked();
}

void Mount::setAxisPosition(int axis, double angle) {
  if (axis < 0 || axis > 1) return;
  std::lock_guard<std::mutex> lk(mu_);
  stopLocked();
  presetShared_[axis].store(AxisPreset{angle, true});
}

void Mount::losePosition(int axis) {
  if (axis < 0 || axis > 1) return;
  std::lock_guard<std::mutex> lk(mu_);
  losePositionLocked(axis);
}

// An axis without a sensor moved in a way its step count does not show.
void Mount::losePositionLocked(int axis) {
  if (cfg_.axis[axis].sensor) return;
  stopLocked();
  presetShared_[axis].store(AxisPreset{0, false});
  pm_.aligned = false;
  positionLost_ = true;
}

void Mount::stopLocked() {
  if (state_ != MountState::Parked) state_ = MountState::Idle;
  tracking_ = false;
  resumeTracking_ = false;
  gotoKind_ = GotoKind::None;
  parkAfter_ = false;
  jogAz_ = jogAlt_ = 0;
  for (auto& g : guideUntilUs_) g = 0;
}

Err Mount::setTracking(bool on) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!on) {
    tracking_ = false;
    resumeTracking_ = false;
    if (state_ == MountState::Tracking) {
      state_ = MountState::Idle;
      gotoKind_ = GotoKind::None;
    }
    return Err::Ok;
  }
  if (!time_.valid()) return Err::NoTime;
  if (!pm_.aligned) return Err::NotAligned;
  Err e = checkReady();
  if (e != Err::Ok) return e;
  tracking_ = true;
  if (state_ == MountState::Idle) retargetCurrentLocked(lastPlannerUs_);
  if (state_ == MountState::Jogging) jogWasTracking_ = true;
  return Err::Ok;
}

Err Mount::park() {
  double tAz, tAlt;
  {
    std::lock_guard<std::mutex> lk(mu_);
    AxisStatus a = statusShared_[0].load();
    tAz = cfg_.parkKeepAz ? a.est : cfg_.parkAz;
    tAlt = clampd(cfg_.parkAlt, cfg_.axis[1].limitMin, cfg_.axis[1].limitMax);
    if (state_ == MountState::Parked) return Err::Ok;
  }
  Err e = gotoEncoder(tAz, tAlt);
  if (e != Err::Ok) return e;
  std::lock_guard<std::mutex> lk(mu_);
  parkAfter_ = true;
  state_ = MountState::Parking;
  return Err::Ok;
}

void Mount::unpark() {
  std::lock_guard<std::mutex> lk(mu_);
  if (state_ == MountState::Parked || state_ == MountState::Parking) {
    state_ = MountState::Idle;
    parkAfter_ = false;
    gotoKind_ = GotoKind::None;
  }
}

Err Mount::jog(double azFrac, double altFrac) {
  std::lock_guard<std::mutex> lk(mu_);
  if (state_ == MountState::Parked || state_ == MountState::Parking) return Err::Parked;
  azFrac = clampd(azFrac, -1, 1);
  altFrac = clampd(altFrac, -1, 1);
  double r = cfg_.jogRates[jogSpeed_];
  int64_t now = lastPlannerUs_;
  if (azFrac == 0 && altFrac == 0) {
    if (state_ == MountState::Jogging) stopJogLocked(now);
    return Err::Ok;
  }
  if (state_ != MountState::Jogging) {
    jogWasTracking_ = (state_ == MountState::Tracking) || (state_ == MountState::Slewing && tracking_ && gotoKind_ == GotoKind::Sky);
    state_ = MountState::Jogging;
    gotoKind_ = GotoKind::None;
  }
  jogAz_ = azFrac * r;
  jogAlt_ = altFrac * r;
  jogDeadman_ = true;
  lastJogUs_ = now;
  return Err::Ok;
}

void Mount::jogRate(double azRate, double altRate) {
  std::lock_guard<std::mutex> lk(mu_);
  if (state_ == MountState::Parked || state_ == MountState::Parking) return;
  int64_t now = lastPlannerUs_;
  if (azRate == 0 && altRate == 0) {
    if (state_ == MountState::Jogging) stopJogLocked(now);
    return;
  }
  if (state_ != MountState::Jogging) {
    jogWasTracking_ = (state_ == MountState::Tracking);
    state_ = MountState::Jogging;
    gotoKind_ = GotoKind::None;
  }
  jogAz_ = clampd(azRate, -cfg_.axis[0].maxRate, cfg_.axis[0].maxRate);
  jogAlt_ = clampd(altRate, -cfg_.axis[1].maxRate, cfg_.axis[1].maxRate);
  jogDeadman_ = false;
  lastJogUs_ = now;
}

double Mount::sunDistanceLocked(const astro::Frame& f, double raApp, double decApp) const {
  double sra, sdec, saz, salt;
  astro::sunApparent(f.T, sra, sdec);
  astro::apparentToHorizon(f, sra, sdec, saz, salt);
  if (salt < -2.0 * kDeg) return kPi;
  return angleBetween(vecFromAngles(raApp, decApp), vecFromAngles(sra, sdec));
}

void Mount::stopJogLocked(int64_t nowUs) {
  jogAz_ = jogAlt_ = 0;
  lastJogUs_ = nowUs;
  // The state stays Jogging until both axes have stopped (see computeRefsLocked).
}

void Mount::setJogSpeed(int idx) {
  std::lock_guard<std::mutex> lk(mu_);
  if (idx >= 0 && idx <= 3) jogSpeed_ = idx;
}

Err Mount::guide(int dir, int ms) {
  std::lock_guard<std::mutex> lk(mu_);
  if (dir < 0 || dir > 3 || ms < 0 || ms > 30000) return Err::BadParam;
  if (state_ != MountState::Tracking) return Err::NoTarget;
  guideUntilUs_[dir] = lastPlannerUs_ + static_cast<int64_t>(ms) * 1000;
  return Err::Ok;
}

bool Mount::guiding() const {
  std::lock_guard<std::mutex> lk(mu_);
  for (int64_t g : guideUntilUs_)
    if (g > lastPlannerUs_) return true;
  return false;
}

void Mount::setTrackRate(TrackRate r) {
  std::lock_guard<std::mutex> lk(mu_);
  trackRate_ = r;
  switch (r) {
    case TrackRate::Sidereal: raDrift_ = 0; break;
    case TrackRate::Lunar: raDrift_ = 13.176 * kDeg / 86400.0; break;
    case TrackRate::Solar: raDrift_ = 0.9856 * kDeg / 86400.0; break;
  }
}

void Mount::setDriveFree(int axis, bool free) {
  std::lock_guard<std::mutex> lk(mu_);
  if (axis < 0 || axis > 1) return;
  if (free && !userFree_[axis]) losePositionLocked(axis);
  userFree_[axis] = free;
  if (free && state_ == MountState::Tracking) resumeTracking_ = true;
  // Re-engaging: track from where the scope is now, not from where it was before the push.
  if (!free && resumeTracking_ && state_ == MountState::Tracking) retargetCurrentLocked(lastPlannerUs_);
  if (free && (state_ == MountState::Slewing || state_ == MountState::Parking)) {
    state_ = MountState::Idle;
    gotoKind_ = GotoKind::None;
  }
}

void Mount::setDriveSwitch(int axis, bool engaged) {
  std::lock_guard<std::mutex> lk(mu_);
  if (axis < 0 || axis > 1) return;
  bool wasFree = switchFree_[axis];
  switchFree_[axis] = !engaged;
  if (!engaged && !wasFree) {
    losePositionLocked(axis);
    if (state_ == MountState::Tracking) resumeTracking_ = true;
    if (state_ == MountState::Slewing || state_ == MountState::Parking) {
      state_ = MountState::Idle;
      gotoKind_ = GotoKind::None;
    }
  }
  if (engaged) {
    slipLatched_[axis] = false;
    clearAlertLocked(std::string("SLIP_") + kAxisName[axis]);
    if (wasFree && resumeTracking_ && state_ == MountState::Tracking) retargetCurrentLocked(lastPlannerUs_);
  }
}

void Mount::drivesOn() {
  std::lock_guard<std::mutex> lk(mu_);
  for (int i = 0; i < 2; i++) {
    userFree_[i] = false;
    slipLatched_[i] = false;
    clearAlertLocked(std::string("SLIP_") + kAxisName[i]);
  }
  if (resumeTracking_ && state_ == MountState::Tracking) retargetCurrentLocked(lastPlannerUs_);
}

bool Mount::currentEncoder(double& tAz, double& tAlt) const {
  AxisStatus a = statusShared_[0].load(), b = statusShared_[1].load();
  tAz = a.est;
  tAlt = b.est;
  return a.encOk && b.encOk && a.homed && b.homed;
}

Pointing Mount::pointingNow() const {
  std::lock_guard<std::mutex> lk(mu_);
  return snap_.pointing;
}

MountSnapshot Mount::snapshot() const {
  std::lock_guard<std::mutex> lk(mu_);
  return snap_;
}

bool Mount::isSlewing() const {
  std::lock_guard<std::mutex> lk(mu_);
  return state_ == MountState::Slewing || state_ == MountState::Parking ||
         (state_ == MountState::Jogging);
}

bool Mount::isParked() const {
  std::lock_guard<std::mutex> lk(mu_);
  return state_ == MountState::Parked;
}

void Mount::publishRefsLocked() {
  for (int i = 0; i < 2; i++) refShared_[i].store(refs_[i]);
}

void Mount::computeRefsLocked(int64_t nowUs, const astro::Frame* f, const AxisStatus st[2]) {
  for (int i = 0; i < 2; i++) {
    refs_[i].mode = AxisMode::Idle;
    refs_[i].rate = 0;
    refs_[i].t0Us = nowUs;
  }
  switch (state_) {
    case MountState::Idle:
      // After an alt/az GoTo: keep converging on the goal (arrival is declared within arriveTol).
      if (gotoKind_ == GotoKind::Encoder) {
        if (axisForcedFree(0) || axisForcedFree(1)) {
          gotoKind_ = GotoKind::None;
          break;
        }
        for (int i = 0; i < 2; i++) {
          refs_[i].mode = AxisMode::Track;
          refs_[i].pos = encGoal_[i];
          refs_[i].rate = 0;
        }
      }
      break;
    case MountState::Parked:
      break;
    case MountState::Jogging: {
      bool stopping = jogAz_ == 0 && jogAlt_ == 0;
      refs_[0].mode = refs_[1].mode = AxisMode::Jog;
      refs_[0].rate = jogAz_;
      refs_[1].rate = jogAlt_;
      if (stopping && std::fabs(st[0].rateCmd) < 1e-9 && std::fabs(st[1].rateCmd) < 1e-9) {
        if (jogWasTracking_ && tracking_ && f && pm_.aligned) {
          retargetCurrentLocked(nowUs);
        } else {
          state_ = MountState::Idle;
        }
        refs_[0].mode = refs_[1].mode = AxisMode::Idle;
      }
      break;
    }
    case MountState::Slewing:
    case MountState::Parking:
    case MountState::Tracking: {
      double pos[2], rate[2] = {0, 0};
      if (gotoKind_ == GotoKind::Sky && haveSky_) {
        if (!f) {
          state_ = MountState::Idle;
          break;
        }
        double altTrue, a1, e1, at1;
        targetEncoderLocked(sky_, *f, pos[0], pos[1], altTrue);
        astro::Frame f1 = *f;
        f1.lst = wrap2Pi(f->lst + kLstPerSecond);
        targetEncoderLocked(sky_, f1, a1, e1, at1);
        pos[0] = st[0].est + wrapPi(pos[0] - st[0].est);
        a1 = pos[0] + wrapPi(a1 - pos[0]);
        rate[0] = a1 - pos[0];
        rate[1] = e1 - pos[1];
        bool below = altTrue < cfg_.horizonAlt;
        bool outside = pos[1] < cfg_.axis[1].limitMin || pos[1] > cfg_.axis[1].limitMax;
        if (below || outside) {
          if (state_ == MountState::Tracking) {
            addAlertLocked("TARGET_SET",
                           below ? "Tracking stopped: the object went below your horizon limit."
                                 : "Tracking stopped: the object left the altitude limits.",
                           1, nowUs);
          } else {
            addAlertLocked("GOTO_STOPPED", "GoTo stopped: the target is outside the limits.", 1, nowUs);
          }
          state_ = MountState::Idle;
          gotoKind_ = GotoKind::None;
          tracking_ = false;
          break;
        }
      } else if (gotoKind_ == GotoKind::Encoder) {
        pos[0] = encGoal_[0];
        pos[1] = encGoal_[1];
      } else {
        state_ = MountState::Idle;
        break;
      }
      for (int i = 0; i < 2; i++) {
        refs_[i].mode = AxisMode::Track;
        refs_[i].pos = pos[i];
        refs_[i].rate = rate[i];
        refs_[i].t0Us = nowUs;
      }
      if (state_ == MountState::Slewing || state_ == MountState::Parking) {
        bool near = std::fabs(st[0].err) * std::cos(st[1].est) < cfg_.arriveTol && std::fabs(st[1].err) < cfg_.arriveTol &&
                    st[0].mode == AxisMode::Track && st[1].mode == AxisMode::Track;
        if (near) {
          if (!arriveSinceUs_) arriveSinceUs_ = nowUs;
          if (nowUs - arriveSinceUs_ > 500000) {
            arriveSinceUs_ = 0;
            if (parkAfter_) {
              state_ = MountState::Parked;
              parkAfter_ = false;
              gotoKind_ = GotoKind::None;
            } else if (gotoKind_ == GotoKind::Sky && tracking_) {
              state_ = MountState::Tracking;
            } else {
              state_ = MountState::Idle;  // an encoder goal stays held (see the Idle case)
              if (gotoKind_ != GotoKind::Encoder) gotoKind_ = GotoKind::None;
            }
          }
        } else {
          arriveSinceUs_ = 0;
        }
      }
      break;
    }
  }
  for (int i = 0; i < 2; i++) {
    if (axisForcedFree(i)) refs_[i].mode = AxisMode::Free;
    refs_[i].serial = serial_[i];
  }
}

void Mount::plannerTick(int64_t nowUs) {
  std::lock_guard<std::mutex> lk(mu_);
  AxisStatus st[2] = {statusShared_[0].load(), statusShared_[1].load()};
  double dt = lastPlannerUs_ ? static_cast<double>(nowUs - lastPlannerUs_) * 1e-6 : 0.0;
  if (dt < 0 || dt > 1.0) dt = 0;
  lastPlannerUs_ = nowUs;
  const bool timeOk = time_.valid();
  const int64_t utc = time_.utc(nowUs);
  astro::Frame f;
  if (timeOk) f = astro::makeFrame(site_, utc);

  // Encoder health.
  for (int i = 0; i < 2; i++) {
    std::string code = std::string("ENC_") + kAxisName[i];
    if (!st[i].encOk) {
      if (!encBadSinceUs_[i]) encBadSinceUs_[i] = nowUs;
      if (nowUs - encBadSinceUs_[i] > 1000000)
        addAlertLocked(code, std::string(kAxisWord[i]) + " angle sensor is not answering. Check its cable.", 2, nowUs);
    } else {
      encBadSinceUs_[i] = 0;
      clearAlertLocked(code);
    }
  }

  // Hand pushes and slips reported by the fast loop.
  for (int i = 0; i < 2; i++) {
    if (st[i].pushCount == lastPushCount_[i]) continue;
    lastPushCount_[i] = st[i].pushCount;
    if (st[i].slipped) {
      slipLatched_[i] = true;
      addAlertLocked(std::string("SLIP_") + kAxisName[i],
                     std::string(kAxisWord[i]) +
                         " drive is slipping or loose. Tighten it and tap Drives on; meanwhile you can push the scope by hand.",
                     1, nowUs);
    }
    if (state_ == MountState::Slewing || state_ == MountState::Parking) {
      addAlertLocked("GOTO_STOPPED", "GoTo stopped because the scope was moved by hand.", 1, nowUs);
      state_ = MountState::Idle;
      gotoKind_ = GotoKind::None;
      parkAfter_ = false;
      resumeTracking_ = false;
      tracking_ = false;
    } else if (state_ == MountState::Tracking) {
      resumeTracking_ = true;
    } else if (state_ == MountState::Jogging) {
      jogAz_ = jogAlt_ = 0;
      state_ = MountState::Idle;
    } else if (state_ == MountState::Idle) {
      gotoKind_ = GotoKind::None;  // stop holding an alt/az goal: the scope never fights a push
    }
  }

  // Re-engage axes that were pushed and are still again (unless they are held free).
  bool anyFree = false;
  for (int i = 0; i < 2; i++) {
    bool isFree = st[i].mode == AxisMode::Free;
    if (isFree && !axisForcedFree(i) && st[i].still && st[i].appliedSerial == serial_[i]) {
      if (resumeTracking_ && state_ == MountState::Tracking) retargetCurrentLocked(nowUs);
      serial_[i]++;
    }
    if (isFree || axisForcedFree(i)) anyFree = true;
  }
  if (!anyFree && resumeTracking_) {
    if (state_ == MountState::Tracking) retargetCurrentLocked(nowUs);
    resumeTracking_ = false;
  }

  // Joystick deadman.
  if (state_ == MountState::Jogging && jogDeadman_ && (jogAz_ != 0 || jogAlt_ != 0) &&
      nowUs - lastJogUs_ > cfg_.jogTimeoutUs) {
    stopJogLocked(nowUs);
  }

  // Guide pulses and non-sidereal drift move the tracked target.
  if (state_ == MountState::Tracking && gotoKind_ == GotoKind::Sky && dt > 0) {
    double g = cfg_.guideRate * kSiderealRate * dt;
    double cd = std::max(0.05, std::cos(sky_.decJ));
    if (guideUntilUs_[0] > nowUs) sky_.decOff += g;
    if (guideUntilUs_[1] > nowUs) sky_.decOff -= g;
    if (guideUntilUs_[2] > nowUs) sky_.raOff += g / cd;
    if (guideUntilUs_[3] > nowUs) sky_.raOff -= g / cd;
    sky_.raOff += raDrift_ * dt;
  }

  // Sun safety for whatever we are moving to or tracking (the target may be a planet near the Sun at dawn).
  if (timeOk && gotoKind_ == GotoKind::Sky && haveSky_ && nowUs - lastSunCheckUs_ >= 1000000) {
    lastSunCheckUs_ = nowUs;
    double raApp, decApp;
    astro::j2000ToApparent(f, sky_.raJ, sky_.decJ, sky_.pmra, sky_.pmdec, raApp, decApp);
    if (sunDistanceLocked(f, raApp, decApp) < kSunStop &&
        (state_ == MountState::Tracking || state_ == MountState::Slewing)) {
      state_ = MountState::Idle;
      gotoKind_ = GotoKind::None;
      tracking_ = false;
      resumeTracking_ = false;
      parkAfter_ = false;
      addAlertLocked("SUN", "Stopped: the target is getting close to the Sun. Never look through the telescope near the Sun.",
                     2, nowUs);
    }
  }

  computeRefsLocked(nowUs, timeOk ? &f : nullptr, st);
  publishRefsLocked();

  // Expire transient alerts after 20 s.
  for (auto it = alerts_.begin(); it != alerts_.end();) {
    if (((it->code == "GOTO_STOPPED" || it->code == "TARGET_SET") && nowUs - it->monoUs > 20000000) ||
        (it->code == "SUN" && nowUs - it->monoUs > 120000000)) {
      it = alerts_.erase(it);
    } else {
      ++it;
    }
  }

  // Snapshot for the UI and protocols.
  MountSnapshot s;
  s.monoUs = nowUs;
  s.utcUs = utc;
  s.timeValid = timeOk;
  s.state = state_;
  s.tracking = tracking_ && (state_ == MountState::Tracking || state_ == MountState::Slewing || resumeTracking_ ||
                             (state_ == MountState::Jogging && jogWasTracking_));
  s.aligned = pm_.aligned;
  s.trackRate = trackRate_;
  s.jogSpeed = jogSpeed_;
  s.axes[0] = st[0];
  s.axes[1] = st[1];
  for (int i = 0; i < 2; i++) {
    s.axisFree[i] = axisForcedFree(i) || st[i].mode == AxisMode::Free;
    s.axisFreeUser[i] = userFree_[i] || switchFree_[i];
    s.axisSlipLatched[i] = slipLatched_[i];
  }
  if (timeOk) {
    s.lst = f.lst;
    s.pointing = pointingLocked(st[0].est, st[1].est, f);
  } else {
    double az, altObs;
    model::encoderToHorizon(pm_, st[0].est, st[1].est, az, altObs);
    s.pointing.az = az;
    s.pointing.altObs = altObs;
    s.pointing.alt = astro::observedToTrue(altObs, site_);
    s.pointing.valid = false;
  }
  if (havePushSky_ && timeOk) {
    TargetInfo t;
    t.set = true;
    t.name = pushSky_.name;
    t.raJ = pushSky_.raJ;
    t.decJ = pushSky_.decJ;
    astro::j2000ToApparent(f, t.raJ, t.decJ, pushSky_.pmra, pushSky_.pmdec, t.raApp, t.decApp);
    if (gotoKind_ == GotoKind::Sky && haveSky_ && pushSky_.raJ == sky_.raJ && pushSky_.decJ == sky_.decJ) {
      t.raApp = wrap2Pi(t.raApp + sky_.raOff);
      t.decApp += sky_.decOff;
    }
    astro::apparentToHorizon(f, t.raApp, t.decApp, t.az, t.alt);
    double altObs = astro::trueToObserved(t.alt, site_);
    double tAz, tAlt;
    model::horizonToEncoder(pm_, t.az, altObs, tAz, tAlt);
    t.dAz = wrapPi(tAz - st[0].est);
    t.dAlt = tAlt - st[1].est;
    if (s.pointing.valid || pm_.aligned) {
      t.dist = angleBetween(vecFromAngles(t.az, altObs), vecFromAngles(s.pointing.az, s.pointing.altObs));
    } else {
      t.dist = std::hypot(t.dAz * std::cos(st[1].est), t.dAlt);
    }
    t.inField = t.dist < cfg_.fieldRadius;
    t.reachable = t.alt >= cfg_.horizonAlt && tAlt >= cfg_.axis[1].limitMin && tAlt <= cfg_.axis[1].limitMax;
    s.target = t;
  }
  s.alerts = alerts_;
  snap_ = std::move(s);
}

}  // namespace dob::motion
