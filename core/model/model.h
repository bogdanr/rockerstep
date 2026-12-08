// Pointing model: maps encoder axis angles <-> observed sky directions.
//
// Frames:
//   encoder angles (tAz, tAlt): what the axis encoders say after direction/zero/linearity correction.
//   mount angles (A, E): ideal axis angles; encoder = mount + mechanical error terms.
//   mount vector m = vecFromAngles(A, E) in the frame of the base (z = az axis).
//   observed horizon vector h = vecFromAngles(az, altObserved) (x = North, y = East, z = Up).
//   h = R * m. R holds the base's orientation and tilt (and absorbs site/clock errors).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../astro/astro.h"
#include "../util/vec.h"

namespace dob::model {

// Mechanical error terms (radians). Fitted once by the sky calibration.
struct MechTerms {
  enum Index { kIE = 0, kCA, kNPAE, kACEC, kACES, kAC2C, kAC2S, kECEC, kECES, kCount };
  double v[kCount] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
  static const char* name(int i);
  static const char* description(int i);
  bool isZero() const;
};

// Encoder = mount + delta(mount).
void mountToEncoder(const MechTerms& t, double A, double E, double& tAz, double& tAlt);
void encoderToMount(const MechTerms& t, double tAz, double tAlt, double& A, double& E);

struct PointingModel {
  MechTerms mech;
  Mat3 R;               // mount -> observed horizon
  bool aligned = false;
  int points = 0;       // number of alignment points behind R
  double rms = 0;       // radians, on-sky RMS of the last fit
  // Local correction at the last sync, on top of the fit: directions near syncH (the fitted direction of
  // the synced point) are rotated by syncRot (axis * angle, horizon frame), fully within kSyncInner and
  // fading to nothing at kSyncOuter. Fits always work without it (haveSync = false).
  bool haveSync = false;
  Vec3 syncH;
  Vec3 syncRot;
};
constexpr double kSyncInner = 5.0 * kDeg;
constexpr double kSyncOuter = 30.0 * kDeg;
// Weight of the sync correction at an angular distance d from the sync point.
double syncWeight(double d);

void horizonToEncoder(const PointingModel& pm, double az, double altObs, double& tAz, double& tAlt);
void encoderToHorizon(const PointingModel& pm, double tAz, double tAlt, double& az, double& altObs);

// A star (or other object) centred in the eyepiece, with the encoder angles at that moment.
struct AlignPoint {
  int id = 0;
  int64_t unixUs = 0;
  double tAz = 0, tAlt = 0;    // encoder axis angles (rad)
  double raJ = 0, decJ = 0;    // J2000 catalogue position (rad)
  double pmra = 0, pmdec = 0;  // mas/yr
  std::string name;
  bool enabled = true;
  double resAz = 0, resAlt = 0;  // residuals after the last fit (rad, az residual scaled by cos alt)
};

// Observed (refracted) horizon direction of a J2000 object at a given time.
Vec3 observedVector(const astro::Site& site, int64_t unixUs, double raJ, double decJ, double pmra = 0,
                    double pmdec = 0);

// Rotation that best maps the mount vectors onto the horizon vectors (Wahba's problem, q-method).
Mat3 solveWahba(const std::vector<Vec3>& mount, const std::vector<Vec3>& horizon, const std::vector<double>& weights);

// Session alignment: fits R only (mechanical terms fixed). One point keeps the tilt of `pm.R` and
// solves the azimuth only. Updates residuals and pm.rms. Returns false if no enabled points.
bool fitRotation(const astro::Site& site, PointingModel& pm, std::vector<AlignPoint>& pts);

// Full sky calibration: R + mechanical terms. Terms are chosen automatically from the number and
// spread of points unless `termMask` is non-zero (bit i = MechTerms index i).
struct CalibrationResult {
  bool ok = false;
  double rmsBefore = 0, rmsAfter = 0;  // radians on sky
  uint32_t termsUsed = 0;
  int iterations = 0;
  std::string message;
};
CalibrationResult fitCalibration(const astro::Site& site, PointingModel& pm, std::vector<AlignPoint>& pts,
                                 uint32_t termMask = 0);

// Computes residuals for all points with the given model; returns RMS (radians).
double computeResiduals(const astro::Site& site, const PointingModel& pm, std::vector<AlignPoint>& pts);

// Small dense Levenberg-Marquardt solver.
struct LmResult {
  int iterations = 0;
  double cost0 = 0, cost = 0;
  bool converged = false;
};
LmResult levenbergMarquardt(int nParams, int nResiduals, const std::function<void(const double*, double*)>& residuals,
                            double* params, int maxIter = 60);

// Symmetric eigen-decomposition (Jacobi) for n <= 6. a is n*n row-major and gets destroyed.
// Eigenvalues in `vals`, eigenvectors as columns of `vecs` (n*n row-major).
void jacobiEigen(int n, double* a, double* vals, double* vecs);

}  // namespace dob::model
