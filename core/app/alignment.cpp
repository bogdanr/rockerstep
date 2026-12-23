#include "alignment.h"

#include <algorithm>
#include <cmath>

namespace dob::app {

bool Alignment::azSensor() const { return mount_.config().axis[0].sensor; }

namespace {
json::Value matJson(const Mat3& m) {
  json::Value a = json::Value::array();
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) a.push(m.m[i][j]);
  return a;
}
bool matFrom(const json::Value& a, Mat3& m) {
  if (!a.isArray() || a.size() != 9) return false;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) m.m[i][j] = a.at(i * 3 + j).asNum();
  if (std::fabs(m.det() - 1.0) > 1e-3) return false;
  m = orthonormalize(m);
  return true;
}
model::AlignPoint pointFrom(const json::Value& o) {
  model::AlignPoint p;
  p.id = o["id"].asInt();
  p.unixUs = static_cast<int64_t>(o["t"].asNum() * 1000.0);
  p.tAz = o["tAz"].asNum() * kDeg;
  p.tAlt = o["tAlt"].asNum() * kDeg;
  p.raJ = o["ra"].asNum() * kDeg;
  p.decJ = o["dec"].asNum() * kDeg;
  p.pmra = o["pmra"].asNum();
  p.pmdec = o["pmdec"].asNum();
  p.name = o["name"].asStr();
  p.enabled = o["enabled"].asBool(true);
  return p;
}
}  // namespace

bool Alignment::capture(int64_t utcUs, Capture& out) {
  double tAz, tAlt;
  if (!mount_.currentEncoder(tAz, tAlt)) return false;
  std::lock_guard<std::mutex> lk(mu_);
  out.id = nextCapture_++;
  out.unixUs = utcUs;
  out.tAz = tAz;
  out.tAlt = tAlt;
  model::encoderToMount(mech_, tAz, tAlt, out.mAz, out.mAlt);
  captures_.push_back(out);
  if (captures_.size() > 8) captures_.erase(captures_.begin());
  return true;
}

void Alignment::refitLocked() {
  model::PointingModel pm = mount_.pointingModel();
  pm.haveSync = false;
  pm.mech = mech_;
  bool any = false;
  for (const auto& p : session_)
    if (p.enabled) any = true;
  if (!any) {
    pm.aligned = false;
    pm.points = 0;
    pm.rms = 0;
    mount_.setModel(pm);
    return;
  }
  int n = 0;
  for (const auto& p : session_)
    if (p.enabled) n++;
  bool fitted = false;
  const bool altSensor = mount_.config().axis[1].sensor;
  if ((mech_.isZero() || !altSensor) && n >= 3) {
    // No sky calibration yet: let 3+ stars also find the altitude zero (and collimation with 4+). Without an
    // altitude sensor the zero is set by hand every night, so it is fitted even on top of a calibration.
    model::PointingModel trial = pm;
    trial.mech = mech_;
    uint32_t mask = 1u << model::MechTerms::kIE;
    if (mech_.isZero() && n >= 4) mask |= 1u << model::MechTerms::kCA;
    std::vector<model::AlignPoint> pts = session_;
    model::CalibrationResult res = model::fitCalibration(mount_.site(), trial, pts, mask);
    if (res.ok) {
      pm = trial;
      session_ = pts;
      sessionMech_ = pm.mech;
      fitted = true;
    }
  }
  if (!fitted) {
    sessionMech_ = model::MechTerms{};
    pm.mech = mech_;
    model::fitRotation(mount_.site(), pm, session_);
  }
  // "Same spot" keeps the least-squares fit; it is the best guess for the whole sky next time.
  // Without an azimuth sensor the azimuth starts from zero at every power-on, so there is nothing to keep.
  if (azSensor()) {
    savedR_ = pm.R;
    savedMech_ = pm.mech;
    haveSavedR_ = true;
  }
  // On top of the fit, a local correction makes the model exact at the newest point (the last sync) and
  // fades out within 30 degrees: the object just centred reads back exactly (planetarium apps, plate
  // solvers) and GoTos near it land in the middle of the field, while the rest of the sky keeps the
  // least-squares fit. Skipped for an implausibly large residual (a misidentified star is better seen
  // in the point list).
  const model::AlignPoint* last = nullptr;
  for (const auto& p : session_)
    if (p.enabled && (!last || p.id > last->id)) last = &p;
  if (last) {
    double A, E;
    model::encoderToMount(pm.mech, last->tAz, last->tAlt, A, E);
    Vec3 hm = pm.R * vecFromAngles(A, E);
    Vec3 ht = model::observedVector(mount_.site(), last->unixUs, last->raJ, last->decJ, last->pmra, last->pmdec);
    double ang = angleBetween(hm, ht);
    Vec3 axis = hm.cross(ht);
    if (ang > 1e-9 && ang < 5.0 * kDeg && axis.norm() > 1e-12) {
      pm.haveSync = true;
      pm.syncH = hm;
      pm.syncRot = axis.normalized() * ang;
    }
  }
  mount_.setModel(pm);
  dirty_ = true;
}

motion::Err Alignment::addPoint(int captureId, int64_t utcNow, double raJ, double decJ, double pmra, double pmdec,
                                const std::string& name, int* newId) {
  model::AlignPoint p;
  if (captureId >= 0) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = std::find_if(captures_.begin(), captures_.end(), [&](const Capture& c) { return c.id == captureId; });
    if (it == captures_.end()) return motion::Err::BadParam;
    p.unixUs = it->unixUs;
    p.tAz = it->tAz;
    p.tAlt = it->tAlt;
  } else {
    if (!mount_.currentEncoder(p.tAz, p.tAlt)) return mount_.positionError();
    p.unixUs = utcNow;
  }
  p.raJ = wrap2Pi(raJ);
  p.decJ = decJ;
  p.pmra = pmra;
  p.pmdec = pmdec;
  p.name = name;
  std::lock_guard<std::mutex> lk(mu_);
  p.id = nextId_++;
  // A new point close to an existing one replaces it (repeated syncs on the same object).
  for (auto it = session_.begin(); it != session_.end();) {
    double d = std::hypot(wrapPi(it->tAz - p.tAz) * std::cos(p.tAlt), it->tAlt - p.tAlt);
    if (d < 1.0 * kDeg) it = session_.erase(it);
    else ++it;
  }
  session_.push_back(p);
  while (session_.size() > 24) session_.erase(session_.begin());
  refitLocked();
  if (newId) *newId = p.id;
  return motion::Err::Ok;
}

bool Alignment::removePoint(int id) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = std::find_if(session_.begin(), session_.end(), [&](const model::AlignPoint& p) { return p.id == id; });
  if (it == session_.end()) return false;
  session_.erase(it);
  refitLocked();
  return true;
}

void Alignment::clearSession() {
  std::lock_guard<std::mutex> lk(mu_);
  session_.clear();
  captures_.clear();
  model::PointingModel pm = mount_.pointingModel();
  pm.aligned = false;
  pm.points = 0;
  pm.rms = 0;
  pm.haveSync = false;
  pm.mech = mech_;
  if (!azSensor()) pm.R = Mat3{};  // an old tilt has no direction without an azimuth zero
  mount_.setModel(pm);
}

bool Alignment::hasSavedSpot() const {
  std::lock_guard<std::mutex> lk(mu_);
  return haveSavedR_ && azSensor();
}

bool Alignment::sameSpot() {
  std::lock_guard<std::mutex> lk(mu_);
  if (!haveSavedR_ || !azSensor()) return false;
  session_.clear();
  model::PointingModel pm = mount_.pointingModel();
  pm.R = savedR_;
  pm.haveSync = false;
  pm.mech = mech_.isZero() ? savedMech_ : mech_;
  pm.aligned = true;
  pm.points = 0;
  pm.rms = 0;
  mount_.setModel(pm);
  return true;
}

motion::Err Alignment::calibAdd(int64_t utcNow, double raJ, double decJ, double pmra, double pmdec,
                                const std::string& name, int* newId) {
  model::AlignPoint p;
  if (!mount_.currentEncoder(p.tAz, p.tAlt)) return mount_.positionError();
  p.unixUs = utcNow;
  p.raJ = wrap2Pi(raJ);
  p.decJ = decJ;
  p.pmra = pmra;
  p.pmdec = pmdec;
  p.name = name;
  std::lock_guard<std::mutex> lk(mu_);
  p.id = nextId_++;
  calib_.push_back(p);
  while (calib_.size() > 40) calib_.erase(calib_.begin());
  dirty_ = true;
  if (newId) *newId = p.id;
  return motion::Err::Ok;
}

bool Alignment::calibRemove(int id) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = std::find_if(calib_.begin(), calib_.end(), [&](const model::AlignPoint& p) { return p.id == id; });
  if (it == calib_.end()) return false;
  calib_.erase(it);
  dirty_ = true;
  return true;
}

void Alignment::calibClear() {
  std::lock_guard<std::mutex> lk(mu_);
  calib_.clear();
  haveLastCalib_ = false;
  dirty_ = true;
}

model::CalibrationResult Alignment::calibFit(bool apply) {
  std::lock_guard<std::mutex> lk(mu_);
  model::PointingModel pm = mount_.pointingModel();
  pm.haveSync = false;  // the old sync correction belongs to the old terms
  pm.mech = mech_;
  std::vector<model::AlignPoint> pts = calib_;
  model::CalibrationResult res = model::fitCalibration(mount_.site(), pm, pts);
  if (res.ok) {
    calib_ = pts;  // with residuals
    lastCalib_ = res;
    haveLastCalib_ = true;
    if (apply) {
      mech_ = pm.mech;
      mount_.setModel(pm);
      if (azSensor()) {
        savedR_ = pm.R;
        haveSavedR_ = true;
      }
      if (!session_.empty()) model::computeResiduals(mount_.site(), pm, session_);
    }
    dirty_ = true;
  }
  return res;
}

void Alignment::resetMechanics() {
  std::lock_guard<std::mutex> lk(mu_);
  mech_ = model::MechTerms{};
  haveLastCalib_ = false;
  refitLocked();
  dirty_ = true;
}

json::Value Alignment::pointsJson(const std::vector<model::AlignPoint>& pts) const {
  json::Value a = json::Value::array();
  for (const auto& p : pts) {
    json::Value o = json::Value::object();
    o.set("id", p.id);
    o.set("name", p.name);
    o.set("t", static_cast<double>(p.unixUs / 1000));
    o.set("ra", p.raJ / kDeg);
    o.set("dec", p.decJ / kDeg);
    o.set("pmra", p.pmra);
    o.set("pmdec", p.pmdec);
    o.set("tAz", p.tAz / kDeg);
    o.set("tAlt", p.tAlt / kDeg);
    o.set("enabled", p.enabled);
    o.set("resAz", p.resAz / kArcsec);
    o.set("resAlt", p.resAlt / kArcsec);
    a.push(o);
  }
  return a;
}

json::Value Alignment::statusJson() const {
  std::lock_guard<std::mutex> lk(mu_);
  model::PointingModel pm = mount_.pointingModel();
  json::Value r = json::Value::object();
  r.set("aligned", pm.aligned);
  r.set("points", static_cast<int>(session_.size()));
  r.set("rms", pm.rms / kArcmin);
  r.set("sameSpotAvailable", haveSavedR_ && azSensor());
  r.set("list", pointsJson(session_));
  json::Value mech = json::Value::object();
  for (int i = 0; i < model::MechTerms::kCount; i++) mech.set(model::MechTerms::name(i), pm.mech.v[i] / kArcmin);
  r.set("mech", mech);
  r.set("calibrated", !mech_.isZero());
  json::Value cal = json::Value::object();
  cal.set("list", pointsJson(calib_));
  if (haveLastCalib_) {
    json::Value last = json::Value::object();
    last.set("rmsBefore", lastCalib_.rmsBefore / kArcmin);
    last.set("rmsAfter", lastCalib_.rmsAfter / kArcmin);
    json::Value terms = json::Value::array();
    for (int i = 0; i < model::MechTerms::kCount; i++)
      if (lastCalib_.termsUsed & (1u << i)) terms.push(model::MechTerms::name(i));
    last.set("terms", terms);
    cal.set("last", last);
  }
  r.set("calib", cal);
  // Tilt of the base relative to the local vertical, from R's z column (for the UI).
  Vec3 up = pm.R * Vec3{0, 0, 1};
  r.set("tilt", std::acos(clampd(up.z, -1.0, 1.0)) / kDeg);
  return r;
}

json::Value Alignment::persistJson() const {
  std::lock_guard<std::mutex> lk(mu_);
  json::Value r = json::Value::object();
  json::Value mech = json::Value::array();
  for (double v : mech_.v) mech.push(v);
  r.set("mech", mech);
  if (haveSavedR_) {
    r.set("savedR", matJson(savedR_));
    json::Value sm = json::Value::array();
    for (double v : savedMech_.v) sm.push(v);
    r.set("savedMech", sm);
  }
  r.set("calib", pointsJson(calib_));
  return r;
}

void Alignment::loadJson(const json::Value& j) {
  std::lock_guard<std::mutex> lk(mu_);
  const json::Value& mech = j["mech"];
  if (mech.isArray() && mech.size() == model::MechTerms::kCount) {
    for (int i = 0; i < model::MechTerms::kCount; i++) {
      double v = mech.at(i).asNum();
      mech_.v[i] = std::isfinite(v) && std::fabs(v) < 0.2 ? v : 0.0;
    }
  }
  Mat3 R;
  if (matFrom(j["savedR"], R)) {
    savedR_ = R;
    haveSavedR_ = true;
    const json::Value& sm = j["savedMech"];
    if (sm.isArray() && sm.size() == model::MechTerms::kCount)
      for (int i = 0; i < model::MechTerms::kCount; i++) {
        double v = sm.at(i).asNum();
        savedMech_.v[i] = std::isfinite(v) && std::fabs(v) < 0.2 ? v : 0.0;
      }
  }
  calib_.clear();
  const json::Value& cal = j["calib"];
  for (size_t i = 0; i < cal.size(); i++) {
    model::AlignPoint p = pointFrom(cal.at(i));
    p.id = nextId_++;
    calib_.push_back(p);
  }
  model::PointingModel pm = mount_.pointingModel();
  pm.mech = mech_;
  if (haveSavedR_ && azSensor()) pm.R = savedR_;  // a good starting tilt for a 1-star alignment
  pm.aligned = false;
  pm.haveSync = false;
  mount_.setModel(pm);
}

}  // namespace dob::app
