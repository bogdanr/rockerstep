#include "model.h"

#include <algorithm>
#include <cmath>

namespace dob::model {

const char* MechTerms::name(int i) {
  static const char* n[kCount] = {"IE", "CA", "NPAE", "ACEC", "ACES", "AC2C", "AC2S", "ECEC", "ECES"};
  return (i >= 0 && i < kCount) ? n[i] : "?";
}

const char* MechTerms::description(int i) {
  static const char* d[kCount] = {
      "altitude encoder zero",
      "tube not square to the altitude axis (collimation)",
      "altitude axis not square to the azimuth axis",
      "azimuth encoder/drum error, once per turn (cos)",
      "azimuth encoder/drum error, once per turn (sin)",
      "azimuth encoder error, twice per turn (cos)",
      "azimuth encoder error, twice per turn (sin)",
      "altitude encoder error and tube flexure (cos)",
      "altitude encoder error (sin)",
  };
  return (i >= 0 && i < kCount) ? d[i] : "?";
}

bool MechTerms::isZero() const {
  for (double x : v)
    if (x != 0) return false;
  return true;
}

namespace {
inline double safeCos(double E) {
  double c = std::cos(E);
  const double kMin = 0.01;  // ~89.4 degrees
  if (std::fabs(c) < kMin) c = c < 0 ? -kMin : kMin;
  return c;
}
}  // namespace

void mountToEncoder(const MechTerms& t, double A, double E, double& tAz, double& tAlt) {
  const double* v = t.v;
  double cE = safeCos(E);
  double tanE = std::sin(E) / cE;
  double dA = v[MechTerms::kACEC] * std::cos(A) + v[MechTerms::kACES] * std::sin(A) +
              v[MechTerms::kAC2C] * std::cos(2 * A) + v[MechTerms::kAC2S] * std::sin(2 * A) + v[MechTerms::kCA] / cE +
              v[MechTerms::kNPAE] * tanE;
  double dE = v[MechTerms::kIE] + v[MechTerms::kECEC] * std::cos(E) + v[MechTerms::kECES] * std::sin(E);
  tAz = A + dA;
  tAlt = E + dE;
}

void encoderToMount(const MechTerms& t, double tAz, double tAlt, double& A, double& E) {
  A = tAz;
  E = tAlt;
  for (int i = 0; i < 8; i++) {
    double pa, pe;
    mountToEncoder(t, A, E, pa, pe);
    A -= (pa - tAz);
    E -= (pe - tAlt);
  }
}

double syncWeight(double d) {
  if (d <= kSyncInner) return 1.0;
  if (d >= kSyncOuter) return 0.0;
  return 0.5 * (1.0 + std::cos(kPi * (d - kSyncInner) / (kSyncOuter - kSyncInner)));
}

void horizonToEncoder(const PointingModel& pm, double az, double altObs, double& tAz, double& tAlt) {
  Vec3 h = vecFromAngles(az, altObs);
  if (pm.haveSync) {
    // Undo the local sync correction: find h0 with rot(w(h0) * syncRot) h0 = h (the rotation is small).
    Vec3 h0 = h;
    for (int k = 0; k < 4; k++) h0 = rotFromVector(pm.syncRot * -syncWeight(angleBetween(h0, pm.syncH))) * h;
    h = h0;
  }
  Vec3 m = pm.R.transposed() * h;
  double A, E;
  anglesFromVec(m, A, E);
  mountToEncoder(pm.mech, A, E, tAz, tAlt);
}

void encoderToHorizon(const PointingModel& pm, double tAz, double tAlt, double& az, double& altObs) {
  double A, E;
  encoderToMount(pm.mech, tAz, tAlt, A, E);
  Vec3 h = pm.R * vecFromAngles(A, E);
  if (pm.haveSync) h = rotFromVector(pm.syncRot * syncWeight(angleBetween(h, pm.syncH))) * h;
  anglesFromVec(h, az, altObs);
  az = wrap2Pi(az);
}

Vec3 observedVector(const astro::Site& site, int64_t unixUs, double raJ, double decJ, double pmra, double pmdec) {
  astro::Frame f = astro::makeFrame(site, unixUs);
  double ra, dec, az, alt;
  astro::j2000ToApparent(f, raJ, decJ, pmra, pmdec, ra, dec);
  astro::apparentToHorizon(f, ra, dec, az, alt);
  return vecFromAngles(az, astro::trueToObserved(alt, site));
}

void jacobiEigen(int n, double* a, double* vals, double* vecs) {
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) vecs[i * n + j] = (i == j) ? 1.0 : 0.0;
  for (int sweep = 0; sweep < 60; sweep++) {
    double off = 0;
    for (int i = 0; i < n; i++)
      for (int j = i + 1; j < n; j++) off += a[i * n + j] * a[i * n + j];
    if (off < 1e-30) break;
    for (int p = 0; p < n; p++) {
      for (int q = p + 1; q < n; q++) {
        double apq = a[p * n + q];
        if (std::fabs(apq) < 1e-300) continue;
        double app = a[p * n + p], aqq = a[q * n + q];
        double theta = (aqq - app) / (2 * apq);
        double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1));
        double c = 1 / std::sqrt(t * t + 1), s = t * c;
        for (int k = 0; k < n; k++) {
          double akp = a[k * n + p], akq = a[k * n + q];
          a[k * n + p] = c * akp - s * akq;
          a[k * n + q] = s * akp + c * akq;
        }
        for (int k = 0; k < n; k++) {
          double apk = a[p * n + k], aqk = a[q * n + k];
          a[p * n + k] = c * apk - s * aqk;
          a[q * n + k] = s * apk + c * aqk;
        }
        for (int k = 0; k < n; k++) {
          double vkp = vecs[k * n + p], vkq = vecs[k * n + q];
          vecs[k * n + p] = c * vkp - s * vkq;
          vecs[k * n + q] = s * vkp + c * vkq;
        }
      }
    }
  }
  for (int i = 0; i < n; i++) vals[i] = a[i * n + i];
}

Mat3 solveWahba(const std::vector<Vec3>& mount, const std::vector<Vec3>& horizon, const std::vector<double>& weights) {
  double B[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
  for (size_t k = 0; k < mount.size() && k < horizon.size(); k++) {
    double w = k < weights.size() ? weights[k] : 1.0;
    const double b[3] = {horizon[k].x, horizon[k].y, horizon[k].z};
    const double r[3] = {mount[k].x, mount[k].y, mount[k].z};
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) B[i][j] += w * b[i] * r[j];
  }
  double sigma = B[0][0] + B[1][1] + B[2][2];
  double z[3] = {B[1][2] - B[2][1], B[2][0] - B[0][2], B[0][1] - B[1][0]};
  double K[16];
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) K[i * 4 + j] = B[i][j] + B[j][i] - (i == j ? sigma : 0.0);
  for (int i = 0; i < 3; i++) {
    K[i * 4 + 3] = z[i];
    K[3 * 4 + i] = z[i];
  }
  K[15] = sigma;
  double vals[4], vecs[16];
  jacobiEigen(4, K, vals, vecs);
  int best = 0;
  for (int i = 1; i < 4; i++)
    if (vals[i] > vals[best]) best = i;
  double q1 = vecs[0 * 4 + best], q2 = vecs[1 * 4 + best], q3 = vecs[2 * 4 + best], q4 = vecs[3 * 4 + best];
  double nq = std::sqrt(q1 * q1 + q2 * q2 + q3 * q3 + q4 * q4);
  q1 /= nq; q2 /= nq; q3 /= nq; q4 /= nq;
  // Attitude matrix A(q) = (q4^2 - |qv|^2) I + 2 qv qv^T - 2 q4 [qv x]; satisfies b = A r.
  Mat3 A;
  double s = q4 * q4 - (q1 * q1 + q2 * q2 + q3 * q3);
  double q[3] = {q1, q2, q3};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) A.m[i][j] = (i == j ? s : 0.0) + 2 * q[i] * q[j];
  // -2 q4 [q x], [q x] = [[0,-q3,q2],[q3,0,-q1],[-q2,q1,0]]
  A.m[0][1] -= 2 * q4 * (-q3);
  A.m[0][2] -= 2 * q4 * (q2);
  A.m[1][0] -= 2 * q4 * (q3);
  A.m[1][2] -= 2 * q4 * (-q1);
  A.m[2][0] -= 2 * q4 * (-q2);
  A.m[2][1] -= 2 * q4 * (q1);
  return orthonormalize(A);
}

double computeResiduals(const astro::Site& site, const PointingModel& pm, std::vector<AlignPoint>& pts) {
  double sum = 0;
  int n = 0;
  for (auto& p : pts) {
    Vec3 h = observedVector(site, p.unixUs, p.raJ, p.decJ, p.pmra, p.pmdec);
    double az, alt, ta, te;
    anglesFromVec(h, az, alt);
    horizonToEncoder(pm, az, alt, ta, te);
    p.resAz = wrapPi(p.tAz - ta) * std::cos(p.tAlt);
    p.resAlt = p.tAlt - te;
    if (p.enabled) {
      sum += p.resAz * p.resAz + p.resAlt * p.resAlt;
      n++;
    }
  }
  return n ? std::sqrt(sum / n) : 0.0;
}

bool fitRotation(const astro::Site& site, PointingModel& pm, std::vector<AlignPoint>& pts) {
  std::vector<Vec3> m, h;
  for (const auto& p : pts) {
    if (!p.enabled) continue;
    double A, E;
    encoderToMount(pm.mech, p.tAz, p.tAlt, A, E);
    m.push_back(vecFromAngles(A, E));
    h.push_back(observedVector(site, p.unixUs, p.raJ, p.decJ, p.pmra, p.pmdec));
  }
  if (m.empty()) return false;
  if (m.size() == 1) {
    Vec3 pred = pm.R * m[0];
    double azPred = std::atan2(pred.y, pred.x);
    double azObs = std::atan2(h[0].y, h[0].x);
    pm.R = orthonormalize(rotZ(wrapPi(azObs - azPred)) * pm.R);
  } else {
    std::vector<double> w(m.size(), 1.0);
    pm.R = solveWahba(m, h, w);
  }
  pm.aligned = true;
  pm.points = static_cast<int>(m.size());
  pm.rms = computeResiduals(site, pm, pts);
  return true;
}

namespace {
bool choleskySolve(int n, std::vector<double>& A, std::vector<double>& b) {
  // In-place Cholesky A = L L^T, then solve.
  for (int j = 0; j < n; j++) {
    double d = A[j * n + j];
    for (int k = 0; k < j; k++) d -= A[j * n + k] * A[j * n + k];
    if (d <= 0) return false;
    d = std::sqrt(d);
    A[j * n + j] = d;
    for (int i = j + 1; i < n; i++) {
      double s = A[i * n + j];
      for (int k = 0; k < j; k++) s -= A[i * n + k] * A[j * n + k];
      A[i * n + j] = s / d;
    }
  }
  for (int i = 0; i < n; i++) {
    double s = b[i];
    for (int k = 0; k < i; k++) s -= A[i * n + k] * b[k];
    b[i] = s / A[i * n + i];
  }
  for (int i = n - 1; i >= 0; i--) {
    double s = b[i];
    for (int k = i + 1; k < n; k++) s -= A[k * n + i] * b[k];
    b[i] = s / A[i * n + i];
  }
  return true;
}
}  // namespace

LmResult levenbergMarquardt(int n, int m, const std::function<void(const double*, double*)>& f, double* p,
                            int maxIter) {
  LmResult res;
  std::vector<double> r(m), rp(m), rm(m), rNew(m), J(static_cast<size_t>(m) * n), A(n * n), g(n), pNew(n);
  f(p, r.data());
  auto costOf = [&](const std::vector<double>& v) {
    double c = 0;
    for (double x : v) c += x * x;
    return 0.5 * c;
  };
  double cost = costOf(r);
  res.cost0 = cost;
  double lambda = 1e-3;
  for (int it = 0; it < maxIter; it++) {
    res.iterations = it + 1;
    for (int j = 0; j < n; j++) {
      double pj = p[j];
      double h = 1e-7 * std::max(1.0, std::fabs(pj));
      p[j] = pj + h;
      f(p, rp.data());
      p[j] = pj - h;
      f(p, rm.data());
      p[j] = pj;
      for (int i = 0; i < m; i++) J[static_cast<size_t>(i) * n + j] = (rp[i] - rm[i]) / (2 * h);
    }
    std::vector<double> JtJ(n * n, 0.0);
    for (int a = 0; a < n; a++) {
      g[a] = 0;
      for (int i = 0; i < m; i++) g[a] += J[static_cast<size_t>(i) * n + a] * r[i];
      for (int b = a; b < n; b++) {
        double s = 0;
        for (int i = 0; i < m; i++) s += J[static_cast<size_t>(i) * n + a] * J[static_cast<size_t>(i) * n + b];
        JtJ[a * n + b] = s;
        JtJ[b * n + a] = s;
      }
    }
    bool improved = false;
    while (lambda < 1e12) {
      A = JtJ;
      for (int a = 0; a < n; a++) A[a * n + a] += lambda * (JtJ[a * n + a] + 1e-12);
      std::vector<double> delta(n);
      for (int a = 0; a < n; a++) delta[a] = -g[a];
      if (!choleskySolve(n, A, delta)) {
        lambda *= 10;
        continue;
      }
      for (int a = 0; a < n; a++) pNew[a] = p[a] + delta[a];
      f(pNew.data(), rNew.data());
      double cNew = costOf(rNew);
      if (cNew < cost) {
        double rel = (cost - cNew) / std::max(cost, 1e-300);
        for (int a = 0; a < n; a++) p[a] = pNew[a];
        r = rNew;
        cost = cNew;
        lambda = std::max(lambda / 3, 1e-12);
        improved = true;
        if (rel < 1e-12) res.converged = true;
        break;
      }
      lambda *= 4;
    }
    if (!improved) {
      res.converged = true;
      break;
    }
    if (res.converged) break;
  }
  res.cost = cost;
  return res;
}

CalibrationResult fitCalibration(const astro::Site& site, PointingModel& pm, std::vector<AlignPoint>& pts,
                                 uint32_t termMask) {
  CalibrationResult out;
  std::vector<int> idx;
  for (size_t i = 0; i < pts.size(); i++)
    if (pts[i].enabled) idx.push_back(static_cast<int>(i));
  const int n = static_cast<int>(idx.size());
  if (n < 3) {
    out.message = "need at least 3 stars";
    return out;
  }
  std::vector<Vec3> h(n);
  std::vector<double> mAz(n), mAlt(n);
  for (int k = 0; k < n; k++) {
    const AlignPoint& p = pts[idx[k]];
    h[k] = observedVector(site, p.unixUs, p.raJ, p.decJ, p.pmra, p.pmdec);
    mAz[k] = p.tAz;
    mAlt[k] = p.tAlt;
  }
  // Coverage: largest azimuth gap and altitude spread.
  std::vector<double> azs(n);
  for (int k = 0; k < n; k++) azs[k] = wrap2Pi(mAz[k]);
  std::sort(azs.begin(), azs.end());
  double maxGap = kTwoPi - (azs.back() - azs.front());
  for (int k = 1; k < n; k++) maxGap = std::max(maxGap, azs[k] - azs[k - 1]);
  double altMin = *std::min_element(mAlt.begin(), mAlt.end());
  double altMax = *std::max_element(mAlt.begin(), mAlt.end());
  double altSpread = altMax - altMin;

  uint32_t mask = termMask;
  if (mask == 0) {
    if (n >= 4) mask |= (1u << MechTerms::kIE) | (1u << MechTerms::kCA);
    if (n >= 6 && altSpread > 25 * kDeg) mask |= (1u << MechTerms::kNPAE);
    if (n >= 8 && altSpread > 30 * kDeg) mask |= (1u << MechTerms::kECEC) | (1u << MechTerms::kECES);
    if (n >= 8 && maxGap < 120 * kDeg) mask |= (1u << MechTerms::kACEC) | (1u << MechTerms::kACES);
    if (n >= 12 && maxGap < 80 * kDeg) mask |= (1u << MechTerms::kAC2C) | (1u << MechTerms::kAC2S);
  }
  std::vector<int> terms;
  for (int i = 0; i < MechTerms::kCount; i++)
    if (mask & (1u << i)) terms.push_back(i);
  out.termsUsed = mask;

  out.rmsBefore = computeResiduals(site, pm, pts);

  // Starting rotation: current R if aligned, otherwise the Wahba solution with the current terms.
  PointingModel start = pm;
  if (!pm.aligned) {
    std::vector<Vec3> mv(n);
    for (int k = 0; k < n; k++) {
      double A, E;
      encoderToMount(pm.mech, mAz[k], mAlt[k], A, E);
      mv[k] = vecFromAngles(A, E);
    }
    start.R = solveWahba(mv, h, std::vector<double>(n, 1.0));
  }
  const Mat3 R0 = start.R;
  const MechTerms mech0 = start.mech;
  const int np = 3 + static_cast<int>(terms.size());
  const int nr = 2 * n + static_cast<int>(terms.size());
  std::vector<double> params(np, 0.0);
  for (size_t t = 0; t < terms.size(); t++) params[3 + t] = mech0.v[terms[t]];

  auto build = [&](const double* p, PointingModel& model) {
    model.R = rotFromVector(Vec3{p[0], p[1], p[2]}) * R0;
    model.mech = mech0;
    for (size_t t = 0; t < terms.size(); t++) model.mech.v[terms[t]] = p[3 + t];
  };
  auto fn = [&](const double* p, double* r) {
    PointingModel model;
    build(p, model);
    for (int k = 0; k < n; k++) {
      double az, alt, ta, te;
      anglesFromVec(h[k], az, alt);
      horizonToEncoder(model, az, alt, ta, te);
      r[2 * k] = wrapPi(mAz[k] - ta) * std::cos(mAlt[k]);
      r[2 * k + 1] = mAlt[k] - te;
    }
    // Weak prior: a 1 degree term costs as much as a 1 arcminute residual.
    for (size_t t = 0; t < terms.size(); t++) r[2 * n + t] = p[3 + t] / 60.0;
  };
  LmResult lm = levenbergMarquardt(np, nr, fn, params.data(), 80);
  out.iterations = lm.iterations;
  PointingModel fitted = pm;
  build(params.data(), fitted);
  fitted.R = orthonormalize(fitted.R);
  fitted.aligned = true;
  fitted.points = n;
  double rmsAfter = computeResiduals(site, fitted, pts);
  if (!std::isfinite(rmsAfter)) {
    computeResiduals(site, pm, pts);
    out.message = "fit failed";
    return out;
  }
  fitted.rms = rmsAfter;
  pm = fitted;
  out.rmsAfter = rmsAfter;
  out.ok = true;
  out.message = "ok";
  return out;
}

}  // namespace dob::model
