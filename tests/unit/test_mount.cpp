// Mount behaviour against the simulated telescope.
#include <cstdio>

#include "astro/astro.h"
#include "astro/timekeeper.h"
#include "hw/devices.h"
#include "motion/mount.h"
#include "sim_world.h"
#include "test.h"

using namespace dob;

namespace {
struct Rig {
  sim::SimWorld w{3};
  astro::TimeKeeper tk;
  motion::Mount m{tk};
  hw::EncoderChannel ch[2];
  int64_t now = 5000000;
  int ticks = 0;

  explicit Rig(bool perfectModel = true) {
    motion::MountConfig c;
    for (int i = 0; i < 2; i++) c.axis[i].stepsPerRad = w.p[i].stepsPerRad;
    c.axis[0].wrap = true;
    c.axis[1].limitMin = -5 * kDeg;
    c.axis[1].limitMax = 90 * kDeg;
    m.configure(c);
    for (int i = 0; i < 2; i++) {
      hw::EncoderCalib cal;
      cal.reverse = w.p[i].encReverse;
      cal.zero = w.p[i].encZero;
      cal.wrapAxis = i == 0;
      ch[i].setCalib(cal);
    }
    tk.set(astro::unixUsFromCivil(2026, 12, 10, 20, 0, 0), now, astro::TimeSource::Phone);
    m.setSite(w.site);
    if (perfectModel) m.setModel(w.truth);
    w.motorsEnabled = true;
    run(1.0);
  }
  int64_t utc() const { return tk.utc(now); }
  void step() {
    const double dt = 0.002;
    w.advance(dt);
    now += 2000;
    double enc[2];
    bool ok[2];
    int64_t steps[2];
    for (int i = 0; i < 2; i++) {
      uint8_t rx[6];
      w.encoderFrame(i, rx);
      ch[i].update(hw::mt6835::decodeAngle(rx));
      enc[i] = ch[i].angle();
      ok[i] = ch[i].ok();
      steps[i] = w.stepPosition(i);
    }
    double rates[2];
    m.motionTick(now, enc, ok, steps, rates);
    w.setStepRate(0, rates[0]);
    w.setStepRate(1, rates[1]);
    if (++ticks % 25 == 0) m.plannerTick(now);
  }
  void run(double seconds) {
    int n = static_cast<int>(seconds / 0.002 + 0.5);
    for (int i = 0; i < n; i++) step();
  }
  // A star near the meridian at the given declination, currently up.
  void starAt(double hourAngleH, double decDeg, double& raJ, double& decJ) {
    double lst = astro::lst(utc(), w.site);
    double raApp = wrap2Pi(lst - hourAngleH * kHourAngle);
    astro::Frame f = astro::makeFrame(w.site, utc());
    astro::apparentToJ2000(f, raApp, decDeg * kDeg, raJ, decJ);
  }
};
}  // namespace

TEST("mount: goto then track for 20 minutes") {
  Rig r;
  double ra, dec;
  r.starAt(-1.5, 35, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "test") == motion::Err::Ok);
  double t = 0;
  while (t < 90 && r.m.snapshot().state != motion::MountState::Tracking) {
    r.run(0.5);
    t += 0.5;
  }
  CHECK(r.m.snapshot().state == motion::MountState::Tracking);
  std::printf("     slew took %.1f s, error at arrival %.1f\"\n", t, r.w.errorTo(ra, dec, r.utc()) / kArcsec);
  CHECK(r.w.errorTo(ra, dec, r.utc()) < 1.0 * kArcmin);
  double worst = 0, sum2 = 0;
  int n = 0;
  for (int k = 0; k < 120; k++) {
    r.run(10);
    double e = r.w.errorTo(ra, dec, r.utc());
    worst = std::max(worst, e);
    sum2 += e * e;
    n++;
  }
  std::printf("     tracking 20 min: rms %.1f\", worst %.1f\"\n", std::sqrt(sum2 / n) / kArcsec, worst / kArcsec);
  CHECK(worst < 20 * kArcsec);
  CHECK(r.m.snapshot().state == motion::MountState::Tracking);
}

TEST("mount: long slew across azimuth zero takes the short way") {
  Rig r;
  r.w.axis[0] = 0.2;  // near the encoder zero
  r.run(2.0);
  double ra, dec;
  r.starAt(3.0, 10, ra, dec);  // far west
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "west") == motion::Err::Ok);
  double startAz = r.w.axis[0];
  double maxTravel = 0;
  for (int k = 0; k < 120 && r.m.snapshot().state != motion::MountState::Tracking; k++) {
    r.run(0.5);
    maxTravel = std::max(maxTravel, std::fabs(r.w.axis[0] - startAz));
  }
  CHECK(r.m.snapshot().state == motion::MountState::Tracking);
  CHECK(maxTravel <= kPi + 0.05);
  r.run(5.0);  // settle: "arrived" is declared within 2'
  CHECK(r.w.errorTo(ra, dec, r.utc()) < 0.5 * kArcmin);
}

TEST("mount: hand push while tracking continues from the new position") {
  Rig r;
  double ra, dec;
  r.starAt(-1.0, 40, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "s") == motion::Err::Ok);
  r.run(60);
  CHECK(r.m.snapshot().state == motion::MountState::Tracking);
  uint32_t pc = r.m.snapshot().axes[0].pushCount;
  double az0before = r.w.axis[0];
  r.w.push[0] = 0.5 * kDeg;
  r.run(2.0);
  r.w.push[0] = 0;
  CHECK(r.m.snapshot().axes[0].pushCount > pc);
  r.run(4.0);
  auto s = r.m.snapshot();
  CHECK(s.state == motion::MountState::Tracking);
  CHECK(!s.axisFree[0]);
  double off = r.w.errorTo(ra, dec, r.utc());
  double pushedAz = (r.w.axis[0] - az0before) / kDeg;
  CHECK(pushedAz > 0.9);  // did not go back
  CHECK(off > 0.1 * kDeg);
  // Tracking holds the new position: measure drift against the sky over 2 minutes.
  double az0, alt0;
  r.w.opticalAxis(az0, alt0);
  auto p0 = r.m.snapshot().pointing;
  r.run(120);
  auto p1 = r.m.snapshot().pointing;
  double drift = angleBetween(vecFromAngles(p0.raJ, p0.decJ), vecFromAngles(p1.raJ, p1.decJ));
  std::printf("     after the push: azimuth moved %.2f deg, off target %.2f deg, drift over 2 min %.1f\"\n", pushedAz,
              off / kDeg, drift / kArcsec);
  CHECK(drift < 20 * kArcsec);
}

TEST("mount: slipping drive is detected and stops the motor") {
  Rig r;
  double ra, dec;
  r.starAt(-1.0, 30, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "s") == motion::Err::Ok);
  r.run(60);
  r.w.engaged[0] = false;
  double t = 0;
  while (t < 40 && !r.m.snapshot().axisSlipLatched[0]) {
    r.run(0.5);
    t += 0.5;
  }
  std::printf("     slip detected after %.1f s\n", t);
  auto s = r.m.snapshot();
  CHECK(s.axisSlipLatched[0]);
  bool alert = false;
  for (auto& a : s.alerts)
    if (a.code == "SLIP_AZ") alert = true;
  CHECK(alert);
  r.run(1.0);
  CHECK(std::fabs(r.w.rate[0]) < 1e-9);
  // Slewing with a disengaged drive is caught within a second.
  r.w.engaged[0] = true;
  r.m.drivesOn();
  r.run(5);
  r.starAt(2.0, 20, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "far") == motion::Err::Ok);
  r.run(1.0);
  r.w.engaged[0] = false;
  t = 0;
  while (t < 5 && !r.m.snapshot().axisSlipLatched[0]) {
    r.run(0.1);
    t += 0.1;
  }
  std::printf("     slip during slew detected after %.1f s\n", t);
  CHECK(r.m.snapshot().axisSlipLatched[0]);
  CHECK(r.m.snapshot().state == motion::MountState::Idle);
}

TEST("mount: joystick deadman stops the motion") {
  Rig r;
  double a0 = r.w.axis[0];
  r.m.setJogSpeed(2);  // 1 deg/s
  CHECK(r.m.jog(1.0, 0) == motion::Err::Ok);
  r.run(3.0);
  double moved = (r.w.axis[0] - a0) / kDeg;
  std::printf("     one jog command moved %.2f deg\n", moved);
  CHECK(moved > 0.1 && moved < 1.0);
  CHECK(std::fabs(r.w.rate[0]) < 1e-9);
  CHECK(r.m.snapshot().state == motion::MountState::Idle);
  // Held joystick (commands every 100 ms) keeps moving.
  a0 = r.w.axis[0];
  for (int k = 0; k < 30; k++) {
    r.m.jog(-1.0, 0);
    r.run(0.1);
  }
  r.m.jog(0, 0);
  r.run(2.0);
  moved = (r.w.axis[0] - a0) / kDeg;
  CHECK(moved < -2.0 && moved > -3.6);
}

TEST("mount: joystick while tracking keeps tracking afterwards") {
  Rig r;
  double ra, dec;
  r.starAt(-0.5, 25, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "s") == motion::Err::Ok);
  r.run(60);
  r.m.setJogSpeed(1);  // 16x sidereal
  for (int k = 0; k < 20; k++) {
    r.m.jog(0, 1.0);
    r.run(0.1);
  }
  r.m.jog(0, 0);
  r.run(3.0);
  auto s = r.m.snapshot();
  CHECK(s.state == motion::MountState::Tracking);
  auto p0 = s.pointing;
  r.run(60);
  auto p1 = r.m.snapshot().pointing;
  CHECK(angleBetween(vecFromAngles(p0.raJ, p0.decJ), vecFromAngles(p1.raJ, p1.decJ)) < 15 * kArcsec);
}

TEST("mount: park, refuse GoTo while parked, unpark") {
  Rig r;
  CHECK(r.m.park() == motion::Err::Ok);
  r.run(60);
  auto s = r.m.snapshot();
  CHECK(s.state == motion::MountState::Parked);
  CHECK_NEAR(r.w.encoderAngle(1) / kDeg, 89.0, 0.05);
  double ra, dec;
  r.starAt(0, 30, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "x") == motion::Err::Parked);
  r.m.unpark();
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "x") == motion::Err::Ok);
}

TEST("mount: refuses targets below the horizon and stops tracking at it") {
  Rig r;
  double ra, dec;
  r.starAt(8.0, -30, ra, dec);  // below the horizon
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "low") == motion::Err::BelowHorizon);
  // A star about to set in the west: 6.5 h west at dec -10 from latitude 44 sets soon.
  r.starAt(5.2, -10, ra, dec);
  motion::Err e = r.m.gotoSky(ra, dec, 0, 0, "setting");
  CHECK(e == motion::Err::Ok);
  bool stopped = false;
  for (int k = 0; k < 200 && !stopped; k++) {
    r.run(10);
    stopped = r.m.snapshot().state == motion::MountState::Idle;
  }
  CHECK(stopped);
}

TEST("mount: guide pulse moves the target north") {
  Rig r;
  double ra, dec;
  r.starAt(-1.0, 30, ra, dec);
  CHECK(r.m.gotoSky(ra, dec, 0, 0, "g") == motion::Err::Ok);
  r.run(60);
  auto p0 = r.m.snapshot().pointing;
  CHECK(r.m.guide(0, 2000) == motion::Err::Ok);
  r.run(8);
  auto p1 = r.m.snapshot().pointing;
  double dDec = (p1.decJ - p0.decJ) / kArcsec;
  std::printf("     guide north 2 s: dDec %.1f\" (expected %.1f\")\n", dDec, 0.5 * 15.04 * 2);
  CHECK_NEAR(dDec, 0.5 * 15.04 * 2, 4.0);
}
