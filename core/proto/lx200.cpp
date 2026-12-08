#include "lx200.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dob::proto {

namespace {

// Separator characters between the fields of an angle or a time.
bool isSep(unsigned char c) {
  return c == ':' || c == '*' || c == 0xDF || c == 0xB0 || c == '\'' || c == '"' || c == ' ';
}

// Parses "[sign]A[sep B[sep C]]" where each field is digits with an optional decimal part.
// UTF-8 degree signs (0xC2 0xB0) count as separators. Returns the number of fields (0 = malformed).
int parseFields(std::string_view s, bool& neg, bool& hasSign, double v[3], bool frac[3]) {
  size_t i = 0;
  while (i < s.size() && s[i] == ' ') i++;
  neg = hasSign = false;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
    neg = s[i] == '-';
    hasSign = true;
    i++;
  }
  int n = 0;
  while (n < 3) {
    if (i >= s.size() || s[i] < '0' || s[i] > '9') return 0;
    double x = 0;
    int digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      x = x * 10 + (s[i] - '0');
      i++;
      if (++digits > 6) return 0;
    }
    frac[n] = false;
    if (i < s.size() && s[i] == '.') {
      i++;
      double scale = 0.1;
      int fd = 0;
      while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        x += (s[i] - '0') * scale;
        scale *= 0.1;
        i++;
        fd++;
      }
      if (fd == 0) return 0;
      frac[n] = true;
    }
    v[n++] = x;
    if (i >= s.size()) break;
    size_t sepStart = i;
    while (i < s.size()) {
      unsigned char c = static_cast<unsigned char>(s[i]);
      if (c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xB0) {
        i += 2;
      } else if (isSep(c)) {
        i++;
      } else {
        break;
      }
    }
    if (i == sepStart) return 0;  // junk after a number
    if (i >= s.size()) break;     // trailing separator, e.g. 45*30'
  }
  if (i < s.size()) return 0;
  for (int k = n; k < 3; k++) {
    v[k] = 0;
    frac[k] = false;
  }
  return n;
}

// D[:M[:S]] as degrees; only the last field may have a decimal part; M and S below 60.
bool fieldsToDegrees(int n, const double v[3], const bool frac[3], double& out) {
  if (n < 1) return false;
  for (int k = 0; k < n - 1; k++)
    if (frac[k]) return false;
  if (n >= 2 && v[1] >= 60) return false;
  if (n >= 3 && v[2] >= 60) return false;
  out = v[0] + v[1] / 60.0 + v[2] / 3600.0;
  return true;
}

int daysInMonth(int y, int m) {
  static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return d[m - 1];
}

std::string_view trimSpaces(std::string_view s) {
  while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
  while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
  return s;
}

// "Dec  8 2026" -> "Dec 08 2026".
std::string buildDate() {
  std::string d = __DATE__;
  if (d.size() == 11 && d[4] == ' ') d[4] = '0';
  return d;
}

}  // namespace

// ---------------------------------------------------------------- formatting

std::string Lx200::formatRa(double hours, bool high) {
  hours = std::fmod(hours, 24.0);
  if (hours < 0) hours += 24.0;
  char b[24];
  if (high) {
    long t = std::lround(hours * 3600.0) % 86400;
    std::snprintf(b, sizeof(b), "%02ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  } else {
    long t = std::lround(hours * 600.0) % 14400;  // tenths of a minute
    std::snprintf(b, sizeof(b), "%02ld:%02ld.%01ld", t / 600, (t / 10) % 60, t % 10);
  }
  return b;
}

std::string Lx200::formatDec(double deg, bool high) {
  double a = std::fabs(deg);
  if (a > 90) a = 90;
  char b[24];
  if (high) {
    long t = std::lround(a * 3600.0);
    char sign = (deg < 0 && t > 0) ? '-' : '+';
    std::snprintf(b, sizeof(b), "%c%02ld*%02ld:%02ld", sign, t / 3600, (t / 60) % 60, t % 60);
  } else {
    long t = std::lround(a * 60.0);
    char sign = (deg < 0 && t > 0) ? '-' : '+';
    std::snprintf(b, sizeof(b), "%c%02ld*%02ld", sign, t / 60, t % 60);
  }
  return b;
}

std::string Lx200::formatAz(double deg, bool high) {
  deg = wrap360(deg);
  char b[24];
  if (high) {
    long t = std::lround(deg * 3600.0) % (360L * 3600);
    std::snprintf(b, sizeof(b), "%03ld*%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  } else {
    long t = std::lround(deg * 60.0) % (360L * 60);
    std::snprintf(b, sizeof(b), "%03ld*%02ld", t / 60, t % 60);
  }
  return b;
}

std::string Lx200::formatHms(double hours) { return formatRa(hours, true); }

std::string Lx200::formatLat(double deg) {
  long t = std::lround(std::fabs(deg) * 60.0);
  if (t > 90 * 60) t = 90 * 60;
  char b[24];
  std::snprintf(b, sizeof(b), "%c%02ld*%02ld", (deg < 0 && t > 0) ? '-' : '+', t / 60, t % 60);
  return b;
}

std::string Lx200::formatLonWest(double eastDeg) {
  double w = wrap180(-eastDeg);
  long t = std::lround(std::fabs(w) * 60.0);
  if (t > 180 * 60) t = 180 * 60;
  char b[24];
  std::snprintf(b, sizeof(b), "%c%03ld*%02ld", (w < 0 && t > 0) ? '-' : '+', t / 60, t % 60);
  return b;
}

std::string Lx200::formatUtcOffset(double h) {
  char b[16];
  double r = std::round(h);
  if (std::fabs(h - r) < 1e-6) {
    std::snprintf(b, sizeof(b), "%+03d", static_cast<int>(r));
  } else {
    std::snprintf(b, sizeof(b), "%+05.1f", h);
  }
  return b;
}

// ---------------------------------------------------------------- parsing

bool Lx200::parseRa(std::string_view s, double& hours) {
  bool neg, sign, frac[3];
  double v[3];
  int n = parseFields(s, neg, sign, v, frac);
  if (n < 2 || sign) return false;  // HH:MM:SS or HH:MM.T
  double h;
  if (!fieldsToDegrees(n, v, frac, h) || h >= 24.0) return false;
  hours = h;
  return true;
}

bool Lx200::parseDec(std::string_view s, double& deg) {
  bool neg, sign, frac[3];
  double v[3];
  int n = parseFields(s, neg, sign, v, frac);
  double d;
  if (n < 2 || !fieldsToDegrees(n, v, frac, d) || d > 90.0) return false;
  deg = neg ? -d : d;
  return true;
}

bool Lx200::parseAz(std::string_view s, double& deg) {
  bool neg, sign, frac[3];
  double v[3];
  int n = parseFields(s, neg, sign, v, frac);
  double d;
  if (n < 2 || neg || !fieldsToDegrees(n, v, frac, d) || d > 360.0) return false;
  deg = wrap360(d);
  return true;
}

bool Lx200::parseLat(std::string_view s, double& deg) { return parseDec(s, deg); }

bool Lx200::parseLonWest(std::string_view s, double& eastDeg) {
  bool neg, sign, frac[3];
  double v[3];
  int n = parseFields(s, neg, sign, v, frac);
  double d;
  if (n < 2 || !fieldsToDegrees(n, v, frac, d)) return false;
  if (sign ? d > 180.0 : d > 360.0) return false;
  double west = neg ? -d : d;
  eastDeg = wrap180(-west);
  return true;
}

bool Lx200::parseTime(std::string_view s, int& h, int& m, int& sec) {
  bool neg, sign, frac[3];
  double v[3];
  int n = parseFields(s, neg, sign, v, frac);
  if (n < 2 || sign || frac[0] || frac[1]) return false;
  if (v[0] >= 24 || v[1] >= 60 || v[2] >= 60) return false;
  h = static_cast<int>(v[0]);
  m = static_cast<int>(v[1]);
  sec = static_cast<int>(v[2]);
  return true;
}

bool Lx200::parseDate(std::string_view s, int& y, int& mo, int& d) {
  s = trimSpaces(s);
  int f[3] = {0, 0, 0};
  int n = 0;
  size_t i = 0;
  while (n < 3) {
    int digits = 0, x = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 4) {
      x = x * 10 + (s[i] - '0');
      i++;
      digits++;
    }
    if (digits == 0 || digits > 2) return false;
    f[n++] = x;
    if (n < 3) {
      if (i >= s.size() || s[i] != '/') return false;
      i++;
    }
  }
  if (i != s.size()) return false;
  mo = f[0];
  d = f[1];
  y = 2000 + f[2];
  if (mo < 1 || mo > 12 || d < 1 || d > daysInMonth(y, mo)) return false;
  return true;
}

bool Lx200::parseUtcOffset(std::string_view s, double& h) {
  s = trimSpaces(s);
  if (s.empty()) return false;
  bool neg = false;
  size_t i = 0;
  if (s[0] == '+' || s[0] == '-') {
    neg = s[0] == '-';
    i = 1;
  }
  double x = 0;
  int digits = 0;
  while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
    x = x * 10 + (s[i] - '0');
    i++;
    if (++digits > 2) return false;
  }
  if (digits == 0) return false;
  if (i < s.size() && s[i] == '.') {
    i++;
    double scale = 0.1;
    int fd = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      x += (s[i] - '0') * scale;
      scale *= 0.1;
      i++;
      fd++;
    }
    if (fd == 0) return false;
  }
  if (i != s.size() || x > 14.0) return false;
  h = neg ? -x : x;
  return true;
}

// ---------------------------------------------------------------- session

Lx200::Lx200(app::App& app) : app_(app) {}

void Lx200::feed(const char* data, size_t n, std::string& out) {
  for (size_t i = 0; i < n; i++) {
    char c = data[i];
    if (c == 0x06) {  // ACK: alignment mode query
      out += 'A';
      inCmd_ = false;
      continue;
    }
    if (!inCmd_) {
      if (c == ':') {
        inCmd_ = true;
        overflow_ = false;
        cmd_.clear();
      }
      continue;  // '#' and stray bytes between commands are ignored
    }
    if (c == '#') {
      if (!overflow_) command(cmd_, out);
      inCmd_ = false;
      cmd_.clear();
      continue;
    }
    if (cmd_.size() >= 64) {
      overflow_ = true;
      continue;
    }
    cmd_ += c;
  }
}

void Lx200::disconnected() {
  if (moving()) {
    moveAz_ = moveAlt_ = 0;
    app_.mount().jogRate(0, 0);
    app_.log("LX200 client left while moving: stopped");
  }
}

double Lx200::rateRadPerSec() const {
  switch (rate_) {
    case 0: return 2.0 * kSiderealRate;
    case 1: return 16.0 * kSiderealRate;
    case 2: return 1.0 * kDeg;
    default: {
      app::Settings s = app_.settings();
      return std::min(s.axis[0].maxSpeed, s.axis[1].maxSpeed) * kDeg;
    }
  }
}

void Lx200::applyMoves() {
  double r = rateRadPerSec();
  app_.mount().jogRate(moveAz_ * r, moveAlt_ * r);
}

double Lx200::tzHoursEast() {
  if (haveOffset_) return -offsetH_;
  return app_.settings().tzMinutes / 60.0;
}

void Lx200::localTime(int& y, int& mo, int& d, int& h, int& mi, int& s) {
  int64_t local = app_.utcNow() + static_cast<int64_t>(std::llround(tzHoursEast() * 3600.0)) * 1000000;
  astro::Civil c = astro::civilFromUnixUs(local);
  y = c.year;
  mo = c.month;
  d = c.day;
  h = c.hour;
  mi = c.minute;
  s = static_cast<int>(c.second);
}

void Lx200::applyTime() {
  if (!haveDate_ || !haveTime_ || !haveOffset_) return;
  int64_t local = astro::unixUsFromCivil(dy_, dmo_, dd_, th_, tmi_, ts_);
  int64_t utc = local + static_cast<int64_t>(std::llround(offsetH_ * 3600.0)) * 1000000;
  app_.setTimeFromClient(utc, astro::TimeSource::Lx200);
}

void Lx200::command(std::string_view c, std::string& out) {
  if (c.empty()) return;
  motion::Mount& m = app_.mount();
  auto starts = [&](const char* p) { return c.substr(0, std::strlen(p)) == p; };
  auto arg = [&](size_t n) { return trimSpaces(c.substr(n)); };
  char b[64];

  // ---- information
  if (c == "GVP") { out += "Rockerstep#"; return; }
  if (c == "GVN") { out += app::kFirmwareVersion; out += '#'; return; }
  if (c == "GVD") { out += buildDate() + "#"; return; }
  if (c == "GVT") { out += __TIME__; out += '#'; return; }
  if (c == "GVF") { out += "Rockerstep "; out += app::kFirmwareVersion; out += '#'; return; }

  // ---- position
  if (c == "GR" || c == "GD" || c == "GA" || c == "GZ") {
    motion::MountSnapshot s = m.snapshot();
    bool j2000 = app_.settings().lx200J2000;
    if (c == "GR") out += formatRa((j2000 ? s.pointing.raJ : s.pointing.raApp) / kHourAngle, high_);
    else if (c == "GD") out += formatDec((j2000 ? s.pointing.decJ : s.pointing.decApp) / kDeg, high_);
    else if (c == "GA") out += formatDec(s.pointing.alt / kDeg, high_);
    else out += formatAz(s.pointing.az / kDeg, high_);
    out += '#';
    return;
  }
  if (c == "Gr") { out += formatRa(raH_, high_) + "#"; return; }
  if (c == "Gd") { out += formatDec(decD_, high_) + "#"; return; }
  if (c == "GS") {
    out += formatHms(astro::lst(app_.utcNow(), m.site()) / kHourAngle) + "#";
    return;
  }
  if (c == "GT") { out += "60.1#"; return; }
  if (c == "U") { high_ = !high_; return; }
  if (c == "P") {
    high_ = !high_;
    out += high_ ? "HIGH PRECISION" : "LOW PRECISION";
    return;
  }

  // ---- time and site
  if (c == "GC" || c == "GL" || c == "Ga") {
    int y, mo, d, h, mi, s;
    localTime(y, mo, d, h, mi, s);
    if (c == "GC") {
      std::snprintf(b, sizeof(b), "%02d/%02d/%02d#", mo, d, y % 100);
    } else if (c == "GL") {
      std::snprintf(b, sizeof(b), "%02d:%02d:%02d#", h, mi, s);
    } else {
      int h12 = h % 12;
      std::snprintf(b, sizeof(b), "%02d:%02d:%02d#", h12 == 0 ? 12 : h12, mi, s);
    }
    out += b;
    return;
  }
  if (c == "GG") { out += formatUtcOffset(-tzHoursEast()) + "#"; return; }
  if (c == "Gt") { out += formatLat(app_.settings().lat) + "#"; return; }
  if (c == "Gg") { out += formatLonWest(app_.settings().lon) + "#"; return; }
  if (c == "Gc") { out += "24#"; return; }
  if (c == "GM" || c == "GN" || c == "GO" || c == "GP") {
    std::string name = app_.settings().siteName.substr(0, 15);
    for (char& ch : name)
      if (ch == '#') ch = ' ';
    out += name + "#";
    return;
  }
  if (starts("SC")) {
    int y, mo, d;
    if (!parseDate(arg(2), y, mo, d)) { out += '0'; return; }
    dy_ = y;
    dmo_ = mo;
    dd_ = d;
    haveDate_ = true;
    out += "1Updating Planetary Data#";
    out.append(30, ' ');
    out += '#';
    applyTime();
    return;
  }
  if (starts("SL")) {
    int h, mi, s;
    if (!parseTime(arg(2), h, mi, s)) { out += '0'; return; }
    th_ = h;
    tmi_ = mi;
    ts_ = s;
    haveTime_ = true;
    out += '1';
    applyTime();
    return;
  }
  if (starts("SG")) {
    double off;
    if (!parseUtcOffset(arg(2), off)) { out += '0'; return; }
    offsetH_ = off;
    haveOffset_ = true;
    out += '1';
    applyTime();
    return;
  }
  if (starts("St")) {
    double lat;
    if (!parseLat(arg(2), lat)) { out += '0'; return; }
    out += '1';
    app::Settings s = app_.settings();
    app_.setSiteFromClient(lat, s.lon, 0, false);
    return;
  }
  if (starts("Sg")) {
    double lon;
    if (!parseLonWest(arg(2), lon)) { out += '0'; return; }
    out += '1';
    app::Settings s = app_.settings();
    app_.setSiteFromClient(s.lat, lon, 0, false);
    return;
  }

  // ---- target
  if (starts("Sr")) {
    double h;
    if (!parseRa(arg(2), h)) { out += '0'; return; }
    raH_ = h;
    haveRa_ = true;
    out += '1';
    return;
  }
  if (starts("Sd")) {
    double d;
    if (!parseDec(arg(2), d)) { out += '0'; return; }
    decD_ = d;
    haveDec_ = true;
    out += '1';
    return;
  }
  if (starts("Sa")) {
    double d;
    if (!parseDec(arg(2), d)) { out += '0'; return; }
    tAltD_ = d;
    haveAlt_ = true;
    out += '1';
    return;
  }
  if (starts("Sz")) {
    double d;
    if (!parseAz(arg(2), d)) { out += '0'; return; }
    tAzD_ = d;
    haveAz_ = true;
    out += '1';
    return;
  }

  // ---- GoTo and sync
  if (c == "MS") {
    if (!haveRa_ || !haveDec_) { out += "2No target set#"; return; }
    bool j2000 = app_.settings().lx200J2000;
    double ra = raH_ * kHourAngle, dec = decD_ * kDeg;
    motion::Err e = j2000 ? m.gotoSky(ra, dec, 0, 0, "LX200 target") : m.gotoApparent(ra, dec, "LX200 target");
    if (e == motion::Err::Ok) {
      moveAz_ = moveAlt_ = 0;
      out += '0';
    } else if (e == motion::Err::BelowHorizon) {
      out += "1Object below horizon#";
    } else {
      out += '2';
      out += motion::errText(e);
      out += '#';
    }
    return;
  }
  if (c == "MA") {
    if (!haveAlt_ || !haveAz_) { out += "1No alt/az target set#"; return; }
    motion::Err e = m.gotoAltAz(tAzD_ * kDeg, tAltD_ * kDeg);
    if (e == motion::Err::Ok) {
      moveAz_ = moveAlt_ = 0;
      out += '0';
    } else {
      out += '1';
      out += motion::errText(e);
      out += '#';
    }
    return;
  }
  if (c == "CM" || c == "CS") {
    motion::Err e = motion::Err::NoTarget;
    if (haveRa_ && haveDec_) {
      // The model changes; the mount keeps tracking from where the scope points (Mount::setModel).
      double ra = raH_ * kHourAngle, dec = decD_ * kDeg;
      e = app_.settings().lx200J2000 ? app_.syncJ2000(ra, dec, "LX200 sync") : app_.syncApparent(ra, dec, "LX200 sync");
    }
    if (e != motion::Err::Ok) app_.log("LX200 sync failed: %s", motion::errCode(e));
    if (c == "CM") out += "N/A#";
    return;
  }

  // ---- motion
  if (c == "Q") {
    bool track = m.snapshot().tracking;
    moveAz_ = moveAlt_ = 0;
    m.stop();
    if (track) m.setTracking(true);  // Meade: :Q# ends slews, tracking goes on
    return;
  }
  if (c.size() == 2 && c[0] == 'Q') {
    switch (c[1]) {
      case 'n': if (moveAlt_ > 0) moveAlt_ = 0; break;
      case 's': if (moveAlt_ < 0) moveAlt_ = 0; break;
      case 'e': if (moveAz_ < 0) moveAz_ = 0; break;
      case 'w': if (moveAz_ > 0) moveAz_ = 0; break;
      default: return;
    }
    applyMoves();
    return;
  }
  if (c.size() == 2 && c[0] == 'M' && c[1] != 0 && std::strchr("nsew", c[1])) {
    switch (c[1]) {
      case 'n': moveAlt_ = 1; break;
      case 's': moveAlt_ = -1; break;
      case 'e': moveAz_ = -1; break;
      case 'w': moveAz_ = 1; break;
    }
    applyMoves();
    return;
  }
  if (starts("Mg") && c.size() >= 4) {
    const char* dirs = "nsew";
    const char* p = std::strchr(dirs, c[2]);
    if (!p || c[2] == 0) return;
    std::string_view digits = arg(3);
    int ms = 0;
    if (digits.empty() || digits.size() > 5) return;
    for (char ch : digits) {
      if (ch < '0' || ch > '9') return;
      ms = ms * 10 + (ch - '0');
    }
    m.guide(static_cast<int>(p - dirs), ms);
    return;
  }
  if (c.size() == 2 && c[0] == 'R') {
    int r = -1;
    switch (c[1]) {
      case 'G': r = 0; break;
      case 'C': r = 1; break;
      case 'M': r = 2; break;
      case 'S': r = 3; break;
      default:
        if (c[1] >= '0' && c[1] <= '9') {
          static const int kMap[10] = {0, 0, 1, 1, 1, 2, 2, 3, 3, 3};
          r = kMap[c[1] - '0'];
        }
    }
    if (r < 0) return;
    rate_ = r;
    if (moving()) applyMoves();
    return;
  }
  if (c == "D") {
    out += m.isSlewing() ? "\x7F#" : "#";
    return;
  }
  if (c == "GW") {
    motion::MountSnapshot s = m.snapshot();
    int pts = m.pointingModel().points;
    out += 'A';
    out += s.tracking ? 'T' : 'N';
    out += static_cast<char>('0' + (pts < 0 ? 0 : pts > 3 ? 3 : pts));
    out += '#';
    return;
  }

  // ---- tracking and park
  if (c == "Te") { out += m.setTracking(true) == motion::Err::Ok ? '1' : '0'; return; }
  if (c == "Td") { m.setTracking(false); out += '1'; return; }
  if (c == "TQ") { m.setTrackRate(motion::TrackRate::Sidereal); return; }
  if (c == "TL") { m.setTrackRate(motion::TrackRate::Lunar); return; }
  if (c == "TS") { m.setTrackRate(motion::TrackRate::Solar); return; }
  if (c == "hP") {
    moveAz_ = moveAlt_ = 0;
    motion::Err e = m.park();
    if (e != motion::Err::Ok) app_.log("LX200 park failed: %s", motion::errCode(e));
    return;
  }
  if (c == "hR" || c == "hU") { m.unpark(); out += '1'; return; }
  if (c == "AA" || c == "AL" || c == "AP") return;

  if (unknownLogged_ < 10) {
    unknownLogged_++;
    std::string shown(c.substr(0, 24));
    for (char& ch : shown)
      if (static_cast<unsigned char>(ch) < 0x20 || static_cast<unsigned char>(ch) > 0x7E) ch = '?';
    app_.log("LX200: unknown command :%s#", shown.c_str());
  }
}

}  // namespace dob::proto
