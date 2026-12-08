#include "astro.h"

#include <algorithm>
#include <cmath>

namespace dob::astro {

namespace {
constexpr double kJ2000UnixS = 946728000.0;  // 2000-01-01T12:00:00 UTC as Unix seconds
constexpr double kArcsecRad = kArcsec;

// TT - UTC in seconds (32.184 s + TAI-UTC). Leap seconds since 2012 are enough here.
double ttMinusUtc(double unixS) {
  double taiUtc = 37.0;
  if (unixS < 1483228800.0) taiUtc = 36.0;  // before 2017-01-01
  if (unixS < 1435708800.0) taiUtc = 35.0;  // before 2015-07-01
  if (unixS < 1341100800.0) taiUtc = 34.0;  // before 2012-07-01
  return 32.184 + taiUtc;
}

double fracPart(double x) { return x - std::floor(x); }
}  // namespace

int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yy + (m <= 2));
}

Civil civilFromUnixUs(int64_t unixUs) {
  int64_t secs = unixUs >= 0 ? unixUs / 1000000 : -((-unixUs + 999999) / 1000000);
  int64_t remUs = unixUs - secs * 1000000;
  int64_t days = secs >= 0 ? secs / 86400 : -((-secs + 86399) / 86400);
  int64_t sod = secs - days * 86400;
  Civil c{};
  unsigned m, d;
  civilFromDays(days, c.year, m, d);
  c.month = static_cast<int>(m);
  c.day = static_cast<int>(d);
  c.hour = static_cast<int>(sod / 3600);
  c.minute = static_cast<int>((sod % 3600) / 60);
  c.second = static_cast<double>(sod % 60) + remUs / 1e6;
  return c;
}

int64_t unixUsFromCivil(int y, int mo, int d, int h, int mi, double s) {
  int64_t days = daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d));
  double secs = static_cast<double>(days) * 86400.0 + h * 3600.0 + mi * 60.0 + s;
  return static_cast<int64_t>(std::llround(secs * 1e6));
}

double jdUtc(int64_t unixUs) { return 2440587.5 + static_cast<double>(unixUs) / 86400e6; }

double centuriesTT(int64_t unixUs) {
  double s = static_cast<double>(unixUs) / 1e6;
  return (s + ttMinusUtc(s) - kJ2000UnixS) / 86400.0 / 36525.0;
}

double daysUT1(int64_t unixUs, double dut1) {
  // Split integer seconds and fraction to keep precision.
  int64_t whole = unixUs / 1000000;
  double frac = static_cast<double>(unixUs - whole * 1000000) / 1e6;
  return (static_cast<double>(whole) - kJ2000UnixS + frac + dut1) / 86400.0;
}

double earthRotationAngle(double du) {
  double f = fracPart(du);
  return wrap2Pi(kTwoPi * (f + 0.7790572732640 + 0.00273781191135448 * du));
}

double gmst(int64_t unixUs, double dut1) {
  double du = daysUT1(unixUs, dut1);
  double t = centuriesTT(unixUs);
  double poly =
      (0.014506 + (4612.156534 + (1.3915817 + (-0.00000044 + (-0.000029956 + (-0.0000000368) * t) * t) * t) * t) * t);
  return wrap2Pi(earthRotationAngle(du) + poly * kArcsecRad);
}

void nutation(double T, double& dpsi, double& deps) {
  double om = (125.04452 - 1934.136261 * T) * kDeg;
  double L = (280.4665 + 36000.7698 * T) * kDeg;
  double Lm = (218.3165 + 481267.8813 * T) * kDeg;
  dpsi = (-17.20 * std::sin(om) - 1.32 * std::sin(2 * L) - 0.23 * std::sin(2 * Lm) + 0.21 * std::sin(2 * om)) * kArcsecRad;
  deps = (9.20 * std::cos(om) + 0.57 * std::cos(2 * L) + 0.10 * std::cos(2 * Lm) - 0.09 * std::cos(2 * om)) * kArcsecRad;
}

double meanObliquity(double T) {
  double e = 84381.406 + (-46.836769 + (-0.0001831 + (0.00200340 + (-0.000000576 - 0.0000000434 * T) * T) * T) * T) * T;
  return e * kArcsecRad;
}

double gast(int64_t unixUs, double dut1) {
  double T = centuriesTT(unixUs);
  double dpsi, deps;
  nutation(T, dpsi, deps);
  double om = (125.04452 - 1934.136261 * T) * kDeg;
  double ee = dpsi * std::cos(meanObliquity(T)) + (0.00264 * std::sin(om) + 0.000063 * std::sin(2 * om)) * kArcsecRad;
  return wrap2Pi(gmst(unixUs, dut1) + ee);
}

double lst(int64_t unixUs, const Site& site) { return wrap2Pi(gast(unixUs, site.dut1) + site.lon); }

namespace {
// Sun's true geometric longitude (mean equinox of date) and orbit parameters, Meeus ch. 25.
void sunLongitude(double T, double& lon, double& ecc, double& perihelion) {
  double L0 = 280.46646 + 36000.76983 * T + 0.0003032 * T * T;
  double M = (357.52911 + 35999.05029 * T - 0.0001537 * T * T) * kDeg;
  double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * std::sin(M) + (0.019993 - 0.000101 * T) * std::sin(2 * M) +
             0.000289 * std::sin(3 * M);
  lon = wrap2Pi((L0 + C) * kDeg);
  ecc = 0.016708634 - 0.000042037 * T - 0.0000001267 * T * T;
  perihelion = (102.93735 + 1.71946 * T + 0.00046 * T * T) * kDeg;
}
}  // namespace

Frame makeFrame(const Site& site, int64_t unixUs) {
  Frame f;
  f.unixUs = unixUs;
  f.T = centuriesTT(unixUs);
  const double t = f.T;
  nutation(t, f.dpsi, f.deps);
  double eps0 = meanObliquity(t);
  f.eps = eps0 + f.deps;
  double zeta = (2306.2181 * t + 0.30188 * t * t + 0.017998 * t * t * t) * kArcsecRad;
  double z = (2306.2181 * t + 1.09468 * t * t + 0.018203 * t * t * t) * kArcsecRad;
  double theta = (2004.3109 * t - 0.42665 * t * t - 0.041833 * t * t * t) * kArcsecRad;
  Mat3 P = rotZ(z) * rotY(-theta) * rotZ(zeta);
  Mat3 N = rotX(f.eps) * rotZ(f.dpsi) * rotX(-eps0);
  f.PN = N * P;
  double om = (125.04452 - 1934.136261 * t) * kDeg;
  double ee = f.dpsi * std::cos(eps0) + (0.00264 * std::sin(om) + 0.000063 * std::sin(2 * om)) * kArcsecRad;
  f.lst = wrap2Pi(gmst(unixUs, site.dut1) + ee + site.lon);
  double lon, e, peri;
  sunLongitude(t, lon, e, peri);
  const double kappa = 20.49552 * kArcsecRad;
  Vec3 vEcl{kappa * (std::sin(lon) - e * std::sin(peri)), kappa * (-std::cos(lon) + e * std::cos(peri)), 0};
  f.aberration = rotX(f.eps) * vEcl;
  f.sinLat = std::sin(site.lat);
  f.cosLat = std::cos(site.lat);
  return f;
}

void j2000ToApparent(const Frame& f, double ra, double dec, double pmraMas, double pmdecMas, double& raApp,
                     double& decApp) {
  if (pmraMas != 0 || pmdecMas != 0) {
    double years = f.T * 100.0;
    double cd = std::cos(dec);
    if (std::fabs(cd) > 1e-9) ra += pmraMas * 1e-3 * kArcsecRad * years / cd;
    dec += pmdecMas * 1e-3 * kArcsecRad * years;
  }
  Vec3 u = vecFromAngles(ra, dec);
  Vec3 v = (f.PN * u + f.aberration).normalized();
  anglesFromVec(v, raApp, decApp);
  raApp = wrap2Pi(raApp);
}

void apparentToJ2000(const Frame& f, double raApp, double decApp, double& ra, double& dec) {
  Vec3 u = vecFromAngles(raApp, decApp);
  // Removing the velocity term inverts the aberration to second order in |v| (~1e-8 rad).
  Vec3 g = (u - f.aberration).normalized();
  Vec3 m = f.PN.transposed() * g;
  anglesFromVec(m, ra, dec);
  ra = wrap2Pi(ra);
}

void apparentToHorizon(const Frame& f, double raApp, double decApp, double& az, double& alt) {
  double H = f.lst - raApp;
  double sd = std::sin(decApp), cd = std::cos(decApp);
  double sh = std::sin(H), ch = std::cos(H);
  double sinAlt = f.sinLat * sd + f.cosLat * cd * ch;
  double y = -cd * sh;
  double x = f.cosLat * sd - f.sinLat * cd * ch;
  alt = std::asin(clampd(sinAlt, -1.0, 1.0));
  az = wrap2Pi(std::atan2(y, x));
}

void horizonToApparent(const Frame& f, double az, double alt, double& raApp, double& decApp) {
  double sa = std::sin(alt), ca = std::cos(alt);
  double sz = std::sin(az), cz = std::cos(az);
  double sinDec = f.sinLat * sa + f.cosLat * ca * cz;
  double y = -ca * sz;
  double x = f.cosLat * sa - f.sinLat * ca * cz;
  decApp = std::asin(clampd(sinDec, -1.0, 1.0));
  double H = std::atan2(y, x);
  raApp = wrap2Pi(f.lst - H);
}

double refraction(double altTrue, const Site& site) {
  if (site.pressHpa <= 0) return 0;
  double h = altTrue / kDeg;
  if (h < -1.0) h = -1.0;
  if (h > 90.0) h = 90.0;
  // Near the horizon: Saemundsson's formula (Meeus 16.4).
  double rs = 0;
  if (h < 10.0) {
    rs = 1.02 / std::tan((h + 10.3 / (h + 5.11)) * kDeg) + 0.0019279;  // arcmin
    rs *= (site.pressHpa / 1010.0) * (283.0 / (273.0 + site.tempC));
    rs = std::max(rs, 0.0) * kArcmin;
    if (h <= 5.0) return rs;
  }
  // Higher up: A tan z + B tan^3 z with the constants of ERFA's refco (Green; Stone), dry air at 0.55 um,
  // applied like ERFA's atioq. Saemundsson's formula is ~5% too strong there.
  double tk = std::clamp(site.tempC, -150.0, 200.0) + 273.15;
  double p = std::clamp(site.pressHpa, 0.0, 10000.0);
  const double wlsq = 0.55 * 0.55;
  double gamma = ((77.53484e-6 + (4.39108e-7 + 3.666e-9 / wlsq) / wlsq) * p) / tk;
  double beta = 4.4474e-6 * tk;
  double refa = gamma * (1.0 - beta);
  double refb = -gamma * (beta - gamma / 2.0);
  double se = std::max(std::sin(h * kDeg), 0.05);
  double ce = std::max(std::cos(h * kDeg), 1e-6);
  double tz = ce / se;
  double w = refb * tz * tz;
  double re = (refa + w) * tz / (1.0 + (refa + 3.0 * w) / (se * se));
  if (h >= 10.0) return re;
  double k = (h - 5.0) / 5.0;  // blend 5..10 degrees
  return (1.0 - k) * rs + k * re;
}

double trueToObserved(double altTrue, const Site& site) { return altTrue + refraction(altTrue, site); }

double observedToTrue(double altObserved, const Site& site) {
  // Newton iteration on f(t) = t + R(t) - observed, with a numerical derivative.
  double t = altObserved - refraction(altObserved, site);
  for (int i = 0; i < 20; i++) {
    double err = trueToObserved(t, site) - altObserved;
    if (std::fabs(err) < 1e-13) break;
    const double h = 1e-6;
    double d = (trueToObserved(t + h, site) - trueToObserved(t - h, site)) / (2 * h);
    if (!(d > 0.1)) d = 1.0;
    t -= err / d;
  }
  return t;
}

void sunApparent(double T, double& ra, double& dec) {
  double lon, e, peri;
  sunLongitude(T, lon, e, peri);
  double om = (125.04 - 1934.136 * T) * kDeg;
  double lam = lon - (0.00569 + 0.00478 * std::sin(om)) * kDeg;
  double eps = meanObliquity(T) + 0.00256 * std::cos(om) * kDeg;
  ra = wrap2Pi(std::atan2(std::cos(eps) * std::sin(lam), std::cos(lam)));
  dec = std::asin(std::sin(eps) * std::sin(lam));
}

}  // namespace dob::astro
