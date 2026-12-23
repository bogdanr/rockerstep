// Alignment and calibration bookkeeping on top of the pointing model.
#pragma once
#include <mutex>
#include <string>
#include <vector>

#include "../model/model.h"
#include "../motion/mount.h"
#include "../util/json.h"

namespace dob::app {

struct Capture {
  int id = 0;
  int64_t unixUs = 0;
  double tAz = 0, tAlt = 0;   // encoder angles (rad)
  double mAz = 0, mAlt = 0;   // mount angles after the mechanical terms (rad), for star identification
};

class Alignment {
 public:
  explicit Alignment(motion::Mount& mount) : mount_(mount) {}

  // Records the current position (for "centre a star, then tell me which one it was").
  bool capture(int64_t utcUs, Capture& out);
  // Adds a session point. captureId < 0 means "the current position now" (a sync).
  // Coordinates are J2000. Refits the base rotation and updates the mount.
  motion::Err addPoint(int captureId, int64_t utcNow, double raJ, double decJ, double pmra, double pmdec,
                       const std::string& name, int* newId = nullptr);
  bool removePoint(int id);
  void clearSession();
  // Restores the base rotation of the previous session ("same spot as last time").
  bool sameSpot();
  bool hasSavedSpot() const;

  // Sky calibration points (separate list; fits the mechanical terms).
  motion::Err calibAdd(int64_t utcNow, double raJ, double decJ, double pmra, double pmdec, const std::string& name,
                       int* newId = nullptr);
  bool calibRemove(int id);
  void calibClear();
  model::CalibrationResult calibFit(bool apply);
  // Clears the mechanical terms (back to an ideal mount).
  void resetMechanics();

  json::Value statusJson() const;        // for the UI
  json::Value persistJson() const;       // what survives a restart
  void loadJson(const json::Value& j);   // from storage
  bool dirty() const { return dirty_; }
  void clearDirty() { dirty_ = false; }

 private:
  void refitLocked();
  bool azSensor() const;
  json::Value pointsJson(const std::vector<model::AlignPoint>& pts) const;

  motion::Mount& mount_;
  mutable std::mutex mu_;
  std::vector<model::AlignPoint> session_;
  std::vector<model::AlignPoint> calib_;
  std::vector<Capture> captures_;
  model::MechTerms mech_;         // from the sky calibration (persistent)
  model::MechTerms sessionMech_;  // estimated by a 3+ star session when there is no calibration
  model::MechTerms savedMech_;    // terms that go with savedR_
  Mat3 savedR_;
  bool haveSavedR_ = false;
  int nextId_ = 1;
  int nextCapture_ = 1;
  bool dirty_ = false;
  model::CalibrationResult lastCalib_;
  bool haveLastCalib_ = false;
};

}  // namespace dob::app
