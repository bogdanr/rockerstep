// JSON, astro and model tests.
#include <random>

#include "../../core/astro/astro.h"
#include "../../core/model/model.h"
#include "../../core/util/json.h"
#include "test.h"

using namespace dob;

TEST("json: parse and dump round trip") {
  std::string err;
  auto v = json::Value::parse(R"({"a":1,"b":[true,false,null,"x\"yé"],"c":{"d":-1.5e3}})", &err);
  CHECK(err.empty());
  CHECK(v.isObject());
  CHECK_NEAR(v["a"].asNum(), 1, 0);
  CHECK(v["b"].at(0).asBool());
  CHECK(v["b"].at(2).isNull());
  CHECK_EQ_STR(v["b"].at(3).asStr(), "x\"y\xc3\xa9");
  CHECK_NEAR(v["c"]["d"].asNum(), -1500, 0);
  CHECK(v["missing"]["deeper"].isNull());
  auto v2 = json::Value::parse(v.dump(), &err);
  CHECK(err.empty());
  CHECK_EQ_STR(v2.dump(), v.dump());
}

TEST("json: rejects bad input") {
  std::string err;
  const char* bad[] = {"", "{", "[1,]", "{\"a\" 1}", "tru", "\"abc", "01", "1.", "{\"a\":1}x", "[\"\x01\"]"};
  for (const char* b : bad) {
    auto v = json::Value::parse(b, &err);
    CHECK_MSG(!err.empty(), std::string("accepted: ") + b);
  }
}

TEST("json: writer") {
  std::string s;
  json::Writer w(s);
  w.beginObject().kv("a", 1.25, 3).kv("s", "q\"").key("arr").beginArray().num(1).num(2.5).null().endArray();
  w.key("o").beginObject().kvBool("t", true).endObject().endObject();
  CHECK_EQ_STR(s, R"({"a":1.25,"s":"q\"","arr":[1,2.5,null],"o":{"t":true}})");
  std::string err;
  json::Value::parse(s, &err);
  CHECK(err.empty());
}

TEST("astro: civil calendar") {
  int64_t t = astro::unixUsFromCivil(2026, 12, 8, 21, 30, 15.25);
  auto c = astro::civilFromUnixUs(t);
  CHECK(c.year == 2026 && c.month == 12 && c.day == 8 && c.hour == 21 && c.minute == 30);
  CHECK_NEAR(c.second, 15.25, 1e-6);
  CHECK(astro::unixUsFromCivil(1970, 1, 1, 0, 0, 0) == 0);
  CHECK(astro::unixUsFromCivil(2000, 1, 1, 12, 0, 0) == 946728000LL * 1000000);
  auto c2 = astro::civilFromUnixUs(-1);
  CHECK(c2.year == 1969 && c2.month == 12 && c2.day == 31 && c2.hour == 23 && c2.minute == 59);
}

TEST("astro: sidereal time (Meeus 12.a, 12.b)") {
  // 1987 April 10, 0h UT: GMST = 13h10m46.3668s
  int64_t t = astro::unixUsFromCivil(1987, 4, 10, 0, 0, 0);
  double g = astro::gmst(t, 0) / kHourAngle;
  CHECK_NEAR(g * 3600, (13 + 10 / 60.0 + 46.3668 / 3600) * 3600, 0.05);
  // 1987 April 10, 19:21:00 UT: GMST = 8h34m57.0896s
  t = astro::unixUsFromCivil(1987, 4, 10, 19, 21, 0);
  g = astro::gmst(t, 0) / kHourAngle;
  CHECK_NEAR(g * 3600, (8 + 34 / 60.0 + 57.0896 / 3600) * 3600, 0.05);
  // 2000-01-01 12:00 UT1: 18.697374558 h
  t = astro::unixUsFromCivil(2000, 1, 1, 12, 0, 0);
  CHECK_NEAR(astro::gmst(t, 0) / kHourAngle, 18.697374558, 2e-6);
}

TEST("astro: nutation (Meeus 22.a)") {
  // 1987 April 10 0h TD: dpsi = -3.788", deps = +9.443" (full series); main terms within 0.5"
  int64_t t = astro::unixUsFromCivil(1987, 4, 10, 0, 0, 0) - static_cast<int64_t>(55.0e6);  // ~TD
  double T = astro::centuriesTT(t);
  double dpsi, deps;
  astro::nutation(T, dpsi, deps);
  CHECK_NEAR(dpsi / kArcsec, -3.788, 0.5);
  CHECK_NEAR(deps / kArcsec, 9.443, 0.2);
}

TEST("astro: apparent place (Meeus 23.a, theta Persei 2028)") {
  // 2028 Nov 13.19 TD. Mean J2000: 2h44m11.986s +49d13'42.48"; pm +0.03425 s/yr, -0.0895"/yr.
  // Apparent: 2h46m14.390s +49d21'07.45"
  double ra = (2 + 44 / 60.0 + 11.986 / 3600) * kHourAngle;
  double dec = (49 + 13 / 60.0 + 42.48 / 3600) * kDeg;
  double pmra = 0.03425 * 15 * std::cos(dec) * 1000;  // mas/yr including cos(dec)
  double pmdec = -0.0895 * 1000;
  int64_t t = astro::unixUsFromCivil(2028, 11, 13, 0, 0, 0) + static_cast<int64_t>(0.19 * 86400e6) -
              static_cast<int64_t>(69.184e6);
  astro::Site site;
  astro::Frame f = astro::makeFrame(site, t);
  double ra2, dec2;
  astro::j2000ToApparent(f, ra, dec, pmra, pmdec, ra2, dec2);
  double expRa = (2 + 46 / 60.0 + 14.390 / 3600) * kHourAngle;
  double expDec = (49 + 21 / 60.0 + 7.45 / 3600) * kDeg;
  CHECK_NEAR(wrapPi(ra2 - expRa) * std::cos(dec) / kArcsec, 0, 1.0);
  CHECK_NEAR((dec2 - expDec) / kArcsec, 0, 1.0);
  // Inverse returns the J2000 position at that date (proper motion included).
  double ra3, dec3;
  astro::apparentToJ2000(f, ra2, dec2, ra3, dec3);
  double years = f.T * 100;
  CHECK_NEAR(wrapPi(ra3 - (ra + pmra * 1e-3 * kArcsec * years / std::cos(dec))) / kArcsec, 0, 0.01);
}

TEST("astro: horizon coordinates (Meeus 13.b, Venus)") {
  astro::Site site;
  site.lat = (38 + 55 / 60.0 + 17 / 3600.0) * kDeg;
  site.lon = -(77 + 3 / 60.0 + 56 / 3600.0) * kDeg;
  astro::Frame f;
  f.sinLat = std::sin(site.lat);
  f.cosLat = std::cos(site.lat);
  double gast = (8 + 34 / 60.0 + 56.853 / 3600) * kHourAngle;
  f.lst = wrap2Pi(gast + site.lon);
  double ra = (23 + 9 / 60.0 + 16.641 / 3600) * kHourAngle;
  double dec = -(6 + 43 / 60.0 + 11.61 / 3600) * kDeg;
  double az, alt;
  astro::apparentToHorizon(f, ra, dec, az, alt);
  CHECK_NEAR(alt / kDeg, 15.1249, 1e-3);
  CHECK_NEAR(az / kDeg, 68.0337 + 180.0, 1e-3);
  double ra2, dec2;
  astro::horizonToApparent(f, az, alt, ra2, dec2);
  CHECK_NEAR(wrapPi(ra2 - ra) / kArcsec, 0, 1e-6);
  CHECK_NEAR((dec2 - dec) / kArcsec, 0, 1e-6);
}

TEST("astro: refraction") {
  astro::Site s;
  s.pressHpa = 1010;
  s.tempC = 10;
  // Bennett: 28.754' at an observed altitude of 0.5 deg; Saemundsson inverse agrees within ~0.3'.
  double obs = 0.5 * kDeg;
  double tr = astro::observedToTrue(obs, s);
  CHECK_NEAR((obs - tr) / kArcmin, 28.754, 0.4);
  for (double a = -1.0; a <= 90.0; a += 0.5) {
    double t = a * kDeg;
    CHECK_NEAR(astro::observedToTrue(astro::trueToObserved(t, s), s), t, 1e-9);
  }
  CHECK_NEAR(astro::refraction(90 * kDeg, s) / kArcsec, 0, 0.5);
  CHECK_NEAR(astro::refraction(45 * kDeg, s) / kArcsec, 58, 3);
  s.pressHpa = 0;
  CHECK(astro::refraction(10 * kDeg, s) == 0);
}

TEST("model: mount/encoder terms round trip") {
  model::MechTerms m;
  for (int i = 0; i < model::MechTerms::kCount; i++) m.v[i] = (0.05 + 0.03 * i) * kDeg * (i % 2 ? -1 : 1);
  for (double A = -3; A < 3.2; A += 0.7)
    for (double E = -0.1; E < 1.5; E += 0.3) {
      double ta, te, A2, E2;
      model::mountToEncoder(m, A, E, ta, te);
      model::encoderToMount(m, ta, te, A2, E2);
      CHECK_NEAR(A2, A, 1e-10);
      CHECK_NEAR(E2, E, 1e-10);
    }
}

TEST("model: Wahba recovers a rotation") {
  std::mt19937 rng(7);
  std::uniform_real_distribution<double> u(-1, 1);
  for (int trial = 0; trial < 20; trial++) {
    Mat3 R = rotFromVector(Vec3{u(rng), u(rng), u(rng)});
    for (int n = 2; n <= 6; n += 4) {
      std::vector<Vec3> m, h;
      for (int k = 0; k < n; k++) {
        Vec3 v = Vec3{u(rng), u(rng), u(rng)}.normalized();
        m.push_back(v);
        h.push_back(R * v);
      }
      Mat3 F = model::solveWahba(m, h, std::vector<double>(n, 1.0));
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) CHECK_NEAR(F.m[i][j], R.m[i][j], 1e-9);
    }
  }
}

namespace {
struct Synth {
  astro::Site site;
  model::PointingModel truth;
  int64_t t0 = astro::unixUsFromCivil(2026, 12, 10, 20, 0, 0);
};

// Makes an alignment point: object at (raJ, decJ) observed at time t through the true model, plus noise.
model::AlignPoint makePoint(const Synth& s, double raJ, double decJ, int64_t t, double noise, std::mt19937& rng) {
  std::normal_distribution<double> nd(0, noise);
  model::AlignPoint p;
  p.unixUs = t;
  p.raJ = raJ;
  p.decJ = decJ;
  Vec3 h = model::observedVector(s.site, t, raJ, decJ);
  double az, alt;
  anglesFromVec(h, az, alt);
  model::horizonToEncoder(s.truth, az, alt, p.tAz, p.tAlt);
  p.tAz += nd(rng) / std::cos(p.tAlt);
  p.tAlt += nd(rng);
  return p;
}

std::vector<model::AlignPoint> skyPoints(const Synth& s, int n, double noise, std::mt19937& rng, double minAlt = 15) {
  std::uniform_real_distribution<double> u(0, 1);
  std::vector<model::AlignPoint> pts;
  int id = 0;
  while (static_cast<int>(pts.size()) < n) {
    double ra = u(rng) * kTwoPi;
    double dec = std::asin(u(rng) * 2 - 1);
    int64_t t = s.t0 + static_cast<int64_t>(pts.size()) * 60000000LL;
    Vec3 h = model::observedVector(s.site, t, ra, dec);
    double az, alt;
    anglesFromVec(h, az, alt);
    if (alt < minAlt * kDeg || alt > 85 * kDeg) continue;
    auto p = makePoint(s, ra, dec, t, noise, rng);
    p.id = ++id;
    pts.push_back(p);
  }
  return pts;
}
}  // namespace

TEST("model: 2-star alignment recovers base orientation and tilt") {
  std::mt19937 rng(11);
  Synth s;
  s.truth.R = rotZ(123 * kDeg) * rotX(1.5 * kDeg) * rotY(-0.8 * kDeg);
  auto pts = skyPoints(s, 2, 0.0, rng, 20);
  model::PointingModel pm;
  CHECK(model::fitRotation(s.site, pm, pts));
  CHECK_NEAR(pm.rms / kArcsec, 0, 0.01);
  // Any direction now maps correctly.
  for (double az = 0; az < 6.3; az += 0.5) {
    double ta1, te1, ta2, te2;
    model::horizonToEncoder(s.truth, az, 40 * kDeg, ta1, te1);
    model::horizonToEncoder(pm, az, 40 * kDeg, ta2, te2);
    CHECK_NEAR(wrapPi(ta1 - ta2) / kArcsec, 0, 0.01);
    CHECK_NEAR((te1 - te2) / kArcsec, 0, 0.01);
  }
}

TEST("model: 1-star alignment solves azimuth, keeps tilt") {
  std::mt19937 rng(12);
  Synth s;
  s.truth.R = rotZ(-40 * kDeg);
  auto pts = skyPoints(s, 1, 0.0, rng, 20);
  model::PointingModel pm;
  CHECK(model::fitRotation(s.site, pm, pts));
  double ta1, te1, ta2, te2;
  model::horizonToEncoder(s.truth, 1.0, 0.5, ta1, te1);
  model::horizonToEncoder(pm, 1.0, 0.5, ta2, te2);
  CHECK_NEAR(wrapPi(ta1 - ta2) / kArcsec, 0, 0.5);
  CHECK_NEAR((te1 - te2) / kArcsec, 0, 0.5);
}

TEST("model: sky calibration recovers mechanical terms") {
  std::mt19937 rng(21);
  Synth s;
  s.truth.R = rotZ(200 * kDeg) * rotX(0.7 * kDeg) * rotY(0.4 * kDeg);
  auto& v = s.truth.mech.v;
  v[model::MechTerms::kIE] = 0.6 * kDeg;
  v[model::MechTerms::kCA] = 0.25 * kDeg;
  v[model::MechTerms::kNPAE] = -0.12 * kDeg;
  v[model::MechTerms::kACEC] = 0.08 * kDeg;
  v[model::MechTerms::kACES] = -0.05 * kDeg;
  v[model::MechTerms::kAC2C] = 0.03 * kDeg;
  v[model::MechTerms::kAC2S] = 0.02 * kDeg;
  v[model::MechTerms::kECEC] = -0.07 * kDeg;
  v[model::MechTerms::kECES] = 0.04 * kDeg;
  auto pts = skyPoints(s, 24, 3 * kArcsec, rng, 10);
  model::PointingModel pm;  // starts from nothing
  auto res = model::fitCalibration(s.site, pm, pts);
  CHECK(res.ok);
  std::printf("     calibration: before %.1f' after %.2f\" in %d iterations, terms 0x%x\n", res.rmsBefore / kArcmin,
              res.rmsAfter / kArcsec, res.iterations, res.termsUsed);
  CHECK(res.rmsAfter < 5 * kArcsec);
  // Pointing check on fresh points (independent of the parameterisation).
  std::mt19937 rng2(99);
  auto test = skyPoints(s, 30, 0.0, rng2, 10);
  double worst = 0;
  for (auto& p : test) {
    Vec3 h = model::observedVector(s.site, p.unixUs, p.raJ, p.decJ);
    double az, alt, ta, te;
    anglesFromVec(h, az, alt);
    model::horizonToEncoder(pm, az, alt, ta, te);
    double e = std::hypot(wrapPi(ta - p.tAz) * std::cos(p.tAlt), te - p.tAlt);
    worst = std::max(worst, e);
  }
  std::printf("     worst pointing error on 30 fresh stars: %.1f\"\n", worst / kArcsec);
  CHECK(worst < 15 * kArcsec);
}
