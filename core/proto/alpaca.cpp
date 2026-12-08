#include "alpaca.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../net/http.h"

namespace dob::proto {

namespace {
constexpr int kInterfaceVersion = 3;
constexpr const char* kDeviceName = "Rockerstep Telescope";
constexpr const char* kUniqueId = "6f0c1d2e-dobc-4a1b-9c3d-000000000001";
constexpr double kSettleTol = 10.0 * kArcsec;     // a slew is finished once both axes are this close
constexpr int64_t kSettleTimeoutUs = 20000000;    // ...or after this long
constexpr double kCommandedTol = 1.0 * kArcmin;   // report the commanded position within this tracking error

std::string num(double v) {
  std::string s;
  json::appendNumber(s, v);
  return s;
}
std::string quoted(std::string_view s) {
  std::string r;
  json::appendQuoted(r, s);
  return r;
}
const char* boolStr(bool b) { return b ? "true" : "false"; }

// Names of the members, by HTTP method.
const char* const kGetPut[] = {"connected", "declinationrate", "doesrefraction", "guideratedeclination",
                               "guideraterightascension", "rightascensionrate", "sideofpier", "siteelevation",
                               "sitelatitude", "sitelongitude", "slewsettletime", "targetdeclination",
                               "targetrightascension", "tracking", "trackingrate", "utcdate"};
const char* const kGetOnly[] = {
    "description", "driverinfo", "driverversion", "interfaceversion", "name", "supportedactions", "alignmentmode",
    "altitude", "aperturearea", "aperturediameter", "athome", "atpark", "azimuth", "canfindhome", "canpark",
    "canpulseguide", "cansetdeclinationrate", "cansetguiderates", "cansetpark", "cansetpierside",
    "cansetrightascensionrate", "cansettracking", "canslew", "canslewaltaz", "canslewaltazasync", "canslewasync",
    "cansync", "cansyncaltaz", "canunpark", "declination", "equatorialsystem", "focallength", "ispulseguiding",
    "rightascension", "siderealtime", "slewing", "trackingrates", "axisrates", "canmoveaxis",
    "destinationsideofpier"};
const char* const kPutOnly[] = {"action", "commandblind", "commandbool", "commandstring", "abortslew", "findhome",
                                "moveaxis", "park", "pulseguide", "setpark", "slewtoaltaz", "slewtoaltazasync",
                                "slewtocoordinates", "slewtocoordinatesasync", "slewtotarget", "slewtotargetasync",
                                "synctoaltaz", "synctocoordinates", "synctotarget", "unpark"};

template <size_t N>
bool inList(const char* const (&list)[N], const std::string& n) {
  for (const char* s : list)
    if (n == s) return true;
  return false;
}

std::string shorten(const std::string& s) { return s.size() > 40 ? s.substr(0, 40) + "..." : s; }
}  // namespace

// ---------------------------------------------------------------- parameters

AlpacaParams::AlpacaParams(std::string_view encoded, bool caseSensitive) : caseSensitive_(caseSensitive) {
  net::parseUrlEncoded(encoded, kv_);
}

const std::string* AlpacaParams::get(std::string_view name) const {
  for (const auto& kv : kv_) {
    if (caseSensitive_ ? kv.first == name : net::iequals(kv.first, name)) return &kv.second;
  }
  return nullptr;
}

bool Alpaca::parseNumber(std::string_view s, double& v) {
  size_t i = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
  size_t digits = 0;
  while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++, digits++;
  if (i < s.size() && s[i] == '.') {
    i++;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++, digits++;
  }
  if (digits == 0) return false;
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
    size_t ed = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++, ed++;
    if (ed == 0) return false;
  }
  if (i != s.size() || s.size() > 40) return false;
  char buf[48];
  std::memcpy(buf, s.data(), s.size());
  buf[s.size()] = 0;
  v = std::strtod(buf, nullptr);
  return std::isfinite(v);
}

bool Alpaca::parseInteger(std::string_view s, long& v) {
  size_t i = 0;
  bool neg = false;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
  if (i >= s.size() || s.size() - i > 9) return false;
  long x = 0;
  for (; i < s.size(); i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    x = x * 10 + (s[i] - '0');
  }
  v = neg ? -x : x;
  return true;
}

// ---------------------------------------------------------------- time

std::string Alpaca::formatUtc(int64_t us) {
  astro::Civil c = astro::civilFromUnixUs(us);
  int64_t frac = us % 1000000;
  if (frac < 0) frac += 1000000;
  char b[64];
  // Seconds with 7 fractional digits, like .NET's "o" format.
  std::snprintf(b, sizeof(b), "%04d-%02d-%02dT%02d:%02d:%02d.%06lld0Z", c.year, c.month, c.day, c.hour, c.minute,
                static_cast<int>(c.second), static_cast<long long>(frac));
  return b;
}

bool Alpaca::parseUtc(std::string_view s, int64_t& out) {
  // yyyy-MM-ddTHH:mm:ss[.fffffff][Z|+hh:mm|-hh:mm]
  auto digits = [&](size_t at, size_t n, int& v) {
    if (at + n > s.size()) return false;
    v = 0;
    for (size_t k = 0; k < n; k++) {
      char c = s[at + k];
      if (c < '0' || c > '9') return false;
      v = v * 10 + (c - '0');
    }
    return true;
  };
  int y, mo, d, h, mi, sec;
  if (!digits(0, 4, y) || s.size() < 19 || s[4] != '-' || !digits(5, 2, mo) || s[7] != '-' || !digits(8, 2, d) ||
      (s[10] != 'T' && s[10] != ' ') || !digits(11, 2, h) || s[13] != ':' || !digits(14, 2, mi) || s[16] != ':' ||
      !digits(17, 2, sec))
    return false;
  if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60) return false;
  size_t i = 19;
  double frac = 0;
  if (i < s.size() && s[i] == '.') {
    i++;
    double scale = 0.1;
    size_t start = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      frac += (s[i] - '0') * scale;
      scale *= 0.1;
      i++;
    }
    if (i == start) return false;
  }
  int64_t offsetS = 0;
  if (i < s.size() && s[i] == 'Z') {
    i++;
  } else if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
    int oh, om;
    bool neg = s[i] == '-';
    if (!digits(i + 1, 2, oh) || i + 3 >= s.size() || s[i + 3] != ':' || !digits(i + 4, 2, om)) return false;
    offsetS = (oh * 3600 + om * 60) * (neg ? -1 : 1);
    i += 6;
  }
  if (i != s.size()) return false;
  out = astro::unixUsFromCivil(y, mo, d, h, mi, sec + frac) - offsetS * 1000000;
  return true;
}

// ---------------------------------------------------------------- discovery

std::string Alpaca::discoveryReply(int alpacaPort) { return "{\"AlpacaPort\":" + std::to_string(alpacaPort) + "}"; }

bool Alpaca::isDiscoveryRequest(const char* data, size_t n) {
  static const char kMsg[] = "alpacadiscovery1";
  return n >= sizeof(kMsg) - 1 && std::memcmp(data, kMsg, sizeof(kMsg) - 1) == 0;
}

// ---------------------------------------------------------------- request plumbing

struct Alpaca::Result {
  int http = 200;
  std::string text;   // plain-text body for HTTP errors
  std::string value;  // JSON of "Value" (empty: no Value)
  int err = 0;
  std::string msg;
  static Result ok(std::string v = {}) {
    Result r;
    r.value = std::move(v);
    return r;
  }
  static Result error(int e, std::string m) {
    Result r;
    r.err = e;
    r.msg = std::move(m);
    return r;
  }
  static Result bad(std::string t) {
    Result r;
    r.http = 400;
    r.text = std::move(t);
    return r;
  }
};

struct Alpaca::Ctx {
  const AlpacaParams& p;
  int64_t now;
  Result fail;
  const std::string* str(const char* n) {
    const std::string* s = p.get(n);
    if (!s) fail = Result::bad(std::string("Missing parameter: ") + n);
    return s;
  }
  bool number(const char* n, double& v) {
    const std::string* s = str(n);
    if (!s) return false;
    if (!parseNumber(*s, v)) {
      fail = Result::bad(std::string("Invalid number for ") + n + ": '" + shorten(*s) + "'");
      return false;
    }
    return true;
  }
  bool integer(const char* n, long& v) {
    const std::string* s = str(n);
    if (!s) return false;
    if (!parseInteger(*s, v)) {
      fail = Result::bad(std::string("Invalid integer for ") + n + ": '" + shorten(*s) + "'");
      return false;
    }
    return true;
  }
  bool boolean(const char* n, bool& v) {
    const std::string* s = str(n);
    if (!s) return false;
    if (net::iequals(*s, "true")) {
      v = true;
    } else if (net::iequals(*s, "false")) {
      v = false;
    } else {
      fail = Result::bad(std::string("Invalid boolean for ") + n + ": '" + shorten(*s) + "'");
      return false;
    }
    return true;
  }
};

Alpaca::Alpaca(app::App& app, int webPort, int alpacaPort) : app_(app), webPort_(webPort), alpacaPort_(alpacaPort) {}

std::string Alpaca::envelope(uint32_t clientTxn, const std::string& value, int err, const std::string& msg) {
  if (++serverTxn_ == 0) serverTxn_ = 1;
  std::string o = "{";
  if (!value.empty()) o += "\"Value\":" + value + ",";
  o += "\"ClientTransactionID\":" + std::to_string(clientTxn);
  o += ",\"ServerTransactionID\":" + std::to_string(serverTxn_);
  o += ",\"ErrorNumber\":" + std::to_string(err);
  o += ",\"ErrorMessage\":" + quoted(msg) + "}";
  return o;
}

AlpacaResponse Alpaca::handle(const AlpacaRequest& req) {
  AlpacaResponse r;
  const std::string& path = req.path;
  if (path == "/setup" || path == "/setup/" || path == "/setup/v1/telescope/0/setup") return setupPage(req);
  if (path.rfind("/management/", 0) == 0) return management(req);
  auto plain = [&](int status, std::string text) {
    r.status = status;
    r.contentType = "text/plain; charset=utf-8";
    r.body = std::move(text);
    return r;
  };
  if (path.rfind("/api/v1/", 0) != 0) return plain(404, "Unknown path " + shorten(path));
  std::string rest = path.substr(8);
  size_t s1 = rest.find('/'), s2 = s1 == std::string::npos ? s1 : rest.find('/', s1 + 1);
  if (s1 == std::string::npos || s2 == std::string::npos || rest.find('/', s2 + 1) != std::string::npos)
    return plain(404, "Unknown path " + shorten(path));
  std::string type = rest.substr(0, s1), number = rest.substr(s1 + 1, s2 - s1 - 1), name = rest.substr(s2 + 1);
  if (type != "telescope") return plain(404, "Unknown device type " + shorten(type));
  if (number != "0") return plain(404, "Unknown device number " + shorten(number));
  bool isGet = req.method == "GET", isPut = req.method == "PUT";
  bool known = inList(kGetPut, name) || inList(kGetOnly, name) || inList(kPutOnly, name);
  if (!known) return plain(404, "Unknown member " + shorten(name));
  if (!isGet && !isPut) return plain(405, "Only GET and PUT are supported");
  if ((isGet && inList(kPutOnly, name)) || (isPut && inList(kGetOnly, name)))
    return plain(405, std::string(name) + (isGet ? " must be called with PUT" : " is read-only (GET)"));

  AlpacaParams params(isGet ? std::string_view(req.query) : std::string_view(req.body), !isGet);
  uint32_t clientTxn = 0;
  if (const std::string* t = params.get("ClientTransactionID")) {
    long v;
    // Values that are not a valid unsigned 32-bit number are returned as 0.
    if (parseInteger(*t, v) && v >= 0) clientTxn = static_cast<uint32_t>(v);
  }
  Ctx ctx{params, app_.hal().monoUs(), Result{}};
  Result res = member(name, isGet, ctx);
  if (res.http != 200) return plain(res.http, res.text);
  r.body = envelope(clientTxn, res.value, res.err, res.msg);
  return r;
}

AlpacaResponse Alpaca::management(const AlpacaRequest& req) {
  AlpacaResponse r;
  AlpacaParams params(req.query, false);
  uint32_t clientTxn = 0;
  if (const std::string* t = params.get("ClientTransactionID")) {
    long v;
    if (parseInteger(*t, v) && v >= 0) clientTxn = static_cast<uint32_t>(v);
  }
  if (req.method != "GET") {
    r.status = 405;
    r.contentType = "text/plain; charset=utf-8";
    r.body = "Only GET is supported";
    return r;
  }
  if (req.path == "/management/apiversions") {
    r.body = envelope(clientTxn, "[1]", 0, "");
  } else if (req.path == "/management/v1/description") {
    std::string v = "{\"ServerName\":\"Rockerstep\",\"Manufacturer\":\"Rockerstep (open source)\",\"ManufacturerVersion\":" +
                    quoted(app::kFirmwareVersion) + ",\"Location\":" + quoted(app_.settings().siteName) + "}";
    r.body = envelope(clientTxn, v, 0, "");
  } else if (req.path == "/management/v1/configureddevices") {
    std::string v = "[{\"DeviceName\":" + quoted(kDeviceName) +
                    ",\"DeviceType\":\"Telescope\",\"DeviceNumber\":0,\"UniqueID\":" + quoted(kUniqueId) + "}]";
    r.body = envelope(clientTxn, v, 0, "");
  } else {
    r.status = 404;
    r.contentType = "text/plain; charset=utf-8";
    r.body = "Unknown management path";
  }
  return r;
}

AlpacaResponse Alpaca::setupPage(const AlpacaRequest& req) {
  AlpacaResponse r;
  r.contentType = "text/html; charset=utf-8";
  std::string host = req.host.empty() ? "rockerstep.local" : req.host;
  std::string url = "http://" + host + (webPort_ == 80 ? std::string() : ":" + std::to_string(webPort_)) + "/";
  std::string safe;
  for (char c : url) {
    if (c == '<' || c == '>' || c == '"' || c == '&' || c == '\'') continue;
    safe += c;
  }
  r.body = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" "
           "content=\"width=device-width\"><title>Rockerstep setup</title></head><body style=\"font-family:sans-serif\">"
           "<h1>Telescope</h1><p>This telescope is set up in its own web interface:</p><p><a href=\"" +
           safe + "\">" + safe + "</a></p><p>ASCOM Alpaca device: Telescope 0 on port " + std::to_string(alpacaPort_) +
           ".</p></body></html>";
  return r;
}

// ---------------------------------------------------------------- mount state as Alpaca sees it

void Alpaca::startedMotion() {
  settling_ = true;
  doneAtUs_ = 0;
  settledAtUs_ = 0;
}

motion::Pointing Alpaca::reported(const motion::MountSnapshot& s) {
  // While tracking on target, report the position the axes are servoing to: it differs from the encoder
  // estimate only by the tracking error (kept under 1 arcminute here), and it does not jitter with the
  // step resolution and the encoder noise.
  // The same holds after an alt/az GoTo, whose goal the mount keeps holding (axes in Track, state idle).
  const motion::AxisStatus& a = s.axes[0];
  const motion::AxisStatus& b = s.axes[1];
  bool servoing = s.state == motion::MountState::Tracking || s.state == motion::MountState::Idle;
  if (s.timeValid && servoing && a.mode == motion::AxisMode::Track && b.mode == motion::AxisMode::Track &&
      std::fabs(a.err) * std::cos(b.est) < kCommandedTol && std::fabs(b.err) < kCommandedTol) {
    return app_.mount().encoderToSky(a.target, b.target, s.utcUs);
  }
  return s.pointing;
}

bool Alpaca::tracking(const motion::MountSnapshot& s) {
  if (trackingCmdUs_ >= 0 && s.monoUs <= trackingCmdUs_) return trackingCmd_;
  return s.tracking;
}

bool Alpaca::slewing() {
  motion::Mount& m = app_.mount();
  int64_t now = app_.hal().monoUs();
  if (m.isSlewing()) {
    doneAtUs_ = 0;
    settledAtUs_ = 0;
    return true;
  }
  if (!settling_) return false;
  // A slew started here: the mount has arrived; wait until the axes have settled on the target, then for
  // SlewSettleTime.
  if (!doneAtUs_) doneAtUs_ = now;
  motion::MountSnapshot s = m.snapshot();
  bool settled = false;
  if (s.monoUs >= doneAtUs_) {
    bool holding = s.axes[0].mode == motion::AxisMode::Track && s.axes[1].mode == motion::AxisMode::Track;
    if (s.state != motion::MountState::Tracking && !holding) {
      settled = true;  // parked or stopped: nothing more will move
    } else {  // tracking, or holding the goal of an alt/az GoTo: wait until both axes are on it
      settled = std::fabs(s.axes[0].err) * std::cos(s.axes[1].est) < kSettleTol &&
                std::fabs(s.axes[1].err) < kSettleTol;
    }
  }
  if (now - doneAtUs_ > kSettleTimeoutUs) settled = true;
  if (!settled) {
    settledAtUs_ = 0;
    return true;
  }
  if (!settledAtUs_) settledAtUs_ = now;
  if (now - settledAtUs_ >= static_cast<int64_t>(slewSettleS_) * 1000000) {
    settling_ = false;
    return false;
  }
  return true;
}

double Alpaca::guideRateDegPerSec() { return app_.settings().guideRate * kSiderealRate / kDeg; }

// ---------------------------------------------------------------- members

Alpaca::Result Alpaca::member(const std::string& n, bool isGet, Ctx& c) {
  using R = Result;
  bool handled = false;
  Result r = common(n, isGet, c, handled);
  if (handled) return r;
  motion::Mount& m = app_.mount();

  // ---- capabilities
  struct Cap {
    const char* name;
    bool v;
  };
  static const Cap kCaps[] = {
      {"canfindhome", false},   {"canpark", true},           {"canpulseguide", true},
      {"cansetdeclinationrate", false}, {"cansetguiderates", false}, {"cansetpark", false},
      {"cansetpierside", false}, {"cansetrightascensionrate", false}, {"cansettracking", true},
      {"canslew", false},       {"canslewaltaz", false},     {"canslewaltazasync", true},
      {"canslewasync", true},   {"cansync", true},           {"cansyncaltaz", false},
      {"canunpark", true},      {"athome", false},           {"doesrefraction", true}};
  if (isGet) {
    for (const Cap& cap : kCaps)
      if (n == cap.name) return R::ok(boolStr(cap.v));
  }
  if (n == "alignmentmode") return R::ok("0");      // alt-az
  if (n == "equatorialsystem") return R::ok("1");   // topocentric (JNow)
  if (n == "trackingrates") return R::ok("[0,1,2]");  // sidereal, lunar, solar

  if (n == "canmoveaxis" || n == "axisrates") {
    long axis;
    if (!c.integer("Axis", axis)) return c.fail;
    if (axis < 0 || axis > 2) return R::error(ascom::kInvalidValue, "Axis must be 0, 1 or 2.");
    if (n == "canmoveaxis") return R::ok(boolStr(axis < 2));
    if (axis == 2) return R::ok("[]");
    return R::ok("[{\"Maximum\":" + num(app_.settings().axis[axis].maxSpeed) + ",\"Minimum\":0}]");
  }

  // ---- position
  if (n == "altitude" || n == "azimuth" || n == "rightascension" || n == "declination") {
    motion::MountSnapshot s = m.snapshot();
    motion::Pointing p = reported(s);
    if (n == "altitude") return R::ok(num(p.alt / kDeg));
    if (n == "azimuth") return R::ok(num(wrap360(p.az / kDeg)));
    if (n == "rightascension") return R::ok(num(wrap2Pi(p.raApp) / kHourAngle));
    return R::ok(num(p.decApp / kDeg));
  }
  if (n == "siderealtime") return R::ok(num(astro::lst(app_.utcNow(), m.site()) / kHourAngle));
  if (n == "atpark") return R::ok(boolStr(m.isParked()));
  if (n == "slewing") return R::ok(boolStr(slewing()));
  if (n == "ispulseguiding") return R::ok(boolStr(m.guiding() || c.now < pulseUntilUs_));

  // ---- optics
  if (n == "aperturearea" || n == "aperturediameter" || n == "focallength") {
    app::Settings s = app_.settings();
    if (n == "focallength") return R::ok(num(s.focal / 1000.0));
    if (n == "aperturediameter") return R::ok(num(s.aperture / 1000.0));
    double rad = s.aperture / 2000.0;
    return R::ok(num(kPi * rad * rad));
  }

  // ---- rates that cannot be changed
  if (n == "declinationrate" || n == "rightascensionrate") {
    if (isGet) return R::ok("0");
    double v;
    if (!c.number(n == "declinationrate" ? "DeclinationRate" : "RightAscensionRate", v)) return c.fail;
    return R::error(ascom::kNotImplemented, "Tracking rate offsets are not supported.");
  }
  if (n == "doesrefraction") {  // PUT (GET handled with the capabilities)
    bool v;
    if (!c.boolean("DoesRefraction", v)) return c.fail;
    return R::error(ascom::kNotImplemented, "Refraction is always applied by the telescope.");
  }
  if (n == "guideratedeclination" || n == "guideraterightascension") {
    if (isGet) return R::ok(num(guideRateDegPerSec()));
    double v;
    if (!c.number(n == "guideratedeclination" ? "GuideRateDeclination" : "GuideRateRightAscension", v)) return c.fail;
    return R::error(ascom::kNotImplemented, "The guide rate is set in the telescope's settings.");
  }
  if (n == "sideofpier") {
    if (!isGet) {
      long v;
      if (!c.integer("SideOfPier", v)) return c.fail;
    }
    return R::error(ascom::kNotImplemented, "Side of pier does not apply to an alt-az mount.");
  }
  if (n == "destinationsideofpier") {
    double ra, dec;
    if (!c.number("RightAscension", ra) || !c.number("Declination", dec)) return c.fail;
    return R::error(ascom::kNotImplemented, "Side of pier does not apply to an alt-az mount.");
  }

  // ---- site and time
  if (n == "siteelevation" || n == "sitelatitude" || n == "sitelongitude") {
    app::Settings s = app_.settings();
    if (isGet) return R::ok(num(n == "siteelevation" ? s.elev : n == "sitelatitude" ? s.lat : s.lon));
    double v;
    if (n == "siteelevation") {
      if (!c.number("SiteElevation", v)) return c.fail;
      if (v < -300 || v > 10000) return R::error(ascom::kInvalidValue, "SiteElevation must be -300..10000 m.");
      app_.setSiteFromClient(s.lat, s.lon, v, true);
    } else if (n == "sitelatitude") {
      if (!c.number("SiteLatitude", v)) return c.fail;
      if (v < -90 || v > 90) return R::error(ascom::kInvalidValue, "SiteLatitude must be -90..90 degrees.");
      app_.setSiteFromClient(v, s.lon, 0, false);
    } else {
      if (!c.number("SiteLongitude", v)) return c.fail;
      if (v < -180 || v > 180) return R::error(ascom::kInvalidValue, "SiteLongitude must be -180..180 degrees.");
      app_.setSiteFromClient(s.lat, v, 0, false);
    }
    return R::ok();
  }
  if (n == "utcdate") {
    if (isGet) return R::ok(quoted(formatUtc(app_.utcNow())));
    const std::string* t = c.str("UTCDate");
    if (!t) return c.fail;
    int64_t utc;
    if (!parseUtc(*t, utc))
      return R::bad("Invalid UTCDate (expected yyyy-MM-ddTHH:mm:ss.fffffffZ): '" + shorten(*t) + "'");
    if (utc < 1600000000LL * 1000000 || utc > 4200000000LL * 1000000)
      return R::error(ascom::kInvalidValue, "UTCDate is not a plausible date.");
    app_.setTimeFromClient(utc, astro::TimeSource::Alpaca);
    return R::ok();
  }

  // ---- slew settings and target
  if (n == "slewsettletime") {
    if (isGet) return R::ok(std::to_string(slewSettleS_));
    long v;
    if (!c.integer("SlewSettleTime", v)) return c.fail;
    if (v < 0 || v > 3600) return R::error(ascom::kInvalidValue, "SlewSettleTime must be 0..3600 s.");
    slewSettleS_ = static_cast<int>(v);
    return R::ok();
  }
  if (n == "targetrightascension" || n == "targetdeclination") {
    bool ra = n == "targetrightascension";
    if (isGet) {
      if (ra ? !haveTargetRa_ : !haveTargetDec_)
        return R::error(ascom::kValueNotSet,
                        ra ? "TargetRightAscension has not been set." : "TargetDeclination has not been set.");
      return R::ok(num(ra ? targetRaH_ : targetDecD_));
    }
    double v;
    if (!c.number(ra ? "TargetRightAscension" : "TargetDeclination", v)) return c.fail;
    if (ra) {
      if (v < 0 || v >= 24) return R::error(ascom::kInvalidValue, "TargetRightAscension must be 0..24 hours.");
      targetRaH_ = v;
      haveTargetRa_ = true;
    } else {
      if (v < -90 || v > 90) return R::error(ascom::kInvalidValue, "TargetDeclination must be -90..90 degrees.");
      targetDecD_ = v;
      haveTargetDec_ = true;
    }
    return R::ok();
  }

  // ---- tracking
  if (n == "tracking") {
    if (isGet) return R::ok(boolStr(tracking(m.snapshot())));
    bool v;
    if (!c.boolean("Tracking", v)) return c.fail;
    if (!connected_) return R::error(ascom::kNotConnected, "Not connected.");
    if (v && m.isParked()) return R::error(ascom::kInvalidWhileParked, "The telescope is parked.");
    motion::Err e = m.setTracking(v);
    if (e != motion::Err::Ok) return R::error(ascom::kInvalidOperation, motion::errText(e));
    trackingCmd_ = v;
    trackingCmdUs_ = c.now;
    return R::ok();
  }
  if (n == "trackingrate") {
    if (isGet) {
      motion::MountSnapshot s = m.snapshot();
      int rate = (trackRateCmdUs_ >= 0 && s.monoUs <= trackRateCmdUs_) ? trackRateCmd_ : static_cast<int>(s.trackRate);
      return R::ok(std::to_string(rate));
    }
    long v;
    if (!c.integer("TrackingRate", v)) return c.fail;
    if (v < 0 || v > 2)
      return R::error(ascom::kInvalidValue, "TrackingRate must be 0 (sidereal), 1 (lunar) or 2 (solar).");
    if (!connected_) return R::error(ascom::kNotConnected, "Not connected.");
    m.setTrackRate(static_cast<motion::TrackRate>(v));
    trackRateCmd_ = static_cast<int>(v);
    trackRateCmdUs_ = c.now;
    return R::ok();
  }

  // ---- methods
  r = methods(n, c, handled);
  if (handled) return r;
  return R::bad("Unhandled member " + n);
}

Alpaca::Result Alpaca::common(const std::string& n, bool isGet, Ctx& c, bool& handled) {
  using R = Result;
  handled = true;
  if (n == "connected") {
    if (isGet) return R::ok(boolStr(connected_));
    bool v;
    if (!c.boolean("Connected", v)) return c.fail;
    if (v && !connected_) {
      // A new session starts without a target (reading it before setting it is an error).
      haveTargetRa_ = haveTargetDec_ = false;
    }
    connected_ = v;
    return R::ok();
  }
  if (n == "description") return R::ok(quoted("Alt-az GoTo Dobsonian telescope (Rockerstep firmware)"));
  if (n == "driverinfo")
    return R::ok(quoted(std::string("Rockerstep telescope firmware ") + app::kFirmwareVersion +
                        ", built-in ASCOM Alpaca driver. Open source (GPL-3.0)."));
  if (n == "driverversion") return R::ok(quoted(app::kFirmwareVersion));
  if (n == "interfaceversion") return R::ok(std::to_string(kInterfaceVersion));
  if (n == "name") return R::ok(quoted(kDeviceName));
  if (n == "supportedactions") return R::ok("[]");
  if (n == "action") {
    const std::string* a = c.str("Action");
    if (!a || !c.str("Parameters")) return c.fail;
    return R::error(ascom::kActionNotImplemented, "Action '" + shorten(*a) + "' is not implemented.");
  }
  if (n == "commandblind" || n == "commandbool" || n == "commandstring") {
    if (!c.str("Command")) return c.fail;
    return R::error(ascom::kNotImplemented, "Raw commands are not supported; use the LX200 port instead.");
  }
  handled = false;
  return R{};
}

Alpaca::Result Alpaca::methods(const std::string& n, Ctx& c, bool& handled) {
  using R = Result;
  handled = true;
  motion::Mount& m = app_.mount();
  auto mapErr = [](motion::Err e) {
    switch (e) {
      case motion::Err::Ok: return R::ok();
      case motion::Err::BelowHorizon:
      case motion::Err::OutOfLimits:
      case motion::Err::BadParam: return R::error(ascom::kInvalidValue, motion::errText(e));
      case motion::Err::Parked: return R::error(ascom::kInvalidWhileParked, motion::errText(e));
      default: return R::error(ascom::kInvalidOperation, motion::errText(e));
    }
  };
  auto ready = [&](R& out) {
    if (!connected_) {
      out = R::error(ascom::kNotConnected, "Not connected.");
      return false;
    }
    if (m.isParked()) {
      out = R::error(ascom::kInvalidWhileParked, motion::errText(motion::Err::Parked));
      return false;
    }
    return true;
  };
  R out;

  if (n == "abortslew") {
    if (!ready(out)) return out;
    bool track = tracking(m.snapshot());
    moveRate_[0] = moveRate_[1] = 0;
    m.stop();
    if (track) m.setTracking(true);  // tracking returns to its state before the slew
    settling_ = false;
    return R::ok();
  }
  if (n == "findhome") return R::error(ascom::kNotImplemented, "There is no home position; the encoders are absolute.");
  if (n == "setpark") return R::error(ascom::kNotImplemented, "The park position is set in the telescope's settings.");
  if (n == "park") {
    if (!connected_) return R::error(ascom::kNotConnected, "Not connected.");
    if (m.isParked()) return R::ok();
    moveRate_[0] = moveRate_[1] = 0;
    motion::Err e = m.park();
    if (e != motion::Err::Ok) return mapErr(e);
    trackingCmd_ = false;
    trackingCmdUs_ = c.now;
    startedMotion();
    return R::ok();
  }
  if (n == "unpark") {
    if (!connected_) return R::error(ascom::kNotConnected, "Not connected.");
    m.unpark();
    return R::ok();
  }
  if (n == "moveaxis") {
    long axis;
    double rate;
    if (!c.integer("Axis", axis) || !c.number("Rate", rate)) return c.fail;
    if (axis < 0 || axis > 2) return R::error(ascom::kInvalidValue, "Axis must be 0 or 1.");
    if (axis == 2) return R::error(ascom::kInvalidValue, "This mount has no third axis.");
    double max = app_.settings().axis[axis].maxSpeed;
    if (std::fabs(rate) > max + 1e-9)
      return R::error(ascom::kInvalidValue, "Rate must be between -" + num(max) + " and " + num(max) + " degrees/s.");
    if (!ready(out)) return out;
    moveRate_[axis] = rate;
    m.jogRate(moveRate_[0] * kDeg, moveRate_[1] * kDeg);
    if (rate != 0) startedMotion();
    return R::ok();
  }
  if (n == "pulseguide") {
    long dir, ms;
    if (!c.integer("Direction", dir) || !c.integer("Duration", ms)) return c.fail;
    if (dir < 0 || dir > 3) return R::error(ascom::kInvalidValue, "Direction must be 0 (N), 1 (S), 2 (E) or 3 (W).");
    if (ms < 0 || ms > 30000) return R::error(ascom::kInvalidValue, "Duration must be 0..30000 ms.");
    if (!ready(out)) return out;
    long mountMs = ms;
    if (dir >= 2) {
      // East/west pulses move the RA coordinate at GuideRateRightAscension, like the RA axis of an
      // equatorial mount (the motion on the sky shrinks with cos(dec)); guiding programs expect this.
      // The mount guides at a constant speed on the sky, so the pulse is shortened by cos(dec).
      motion::MountSnapshot s = m.snapshot();
      double cd = std::max(0.05, std::cos(reported(s).decJ));
      mountMs = std::lround(static_cast<double>(ms) * cd);
    }
    motion::Err e = m.guide(static_cast<int>(dir), static_cast<int>(mountMs));
    if (e == motion::Err::NoTarget) return R::error(ascom::kInvalidOperation, "Pulse guiding needs tracking on.");
    if (e != motion::Err::Ok) return mapErr(e);
    // Report guiding for the whole duration, plus the 20 Hz planner's latency.
    pulseUntilUs_ = std::max(pulseUntilUs_, c.now + ms * 1000 + 150000);
    return R::ok();
  }
  if (n == "slewtocoordinates" || n == "synctoaltaz" || n == "slewtoaltaz") {
    double a, b;
    bool eq = n == "slewtocoordinates";
    if (!c.number(eq ? "RightAscension" : "Azimuth", a) || !c.number(eq ? "Declination" : "Altitude", b)) return c.fail;
    return R::error(ascom::kNotImplemented, n == "synctoaltaz" ? "Sync to alt/az is not supported."
                                                               : "Only asynchronous slews are supported.");
  }
  if (n == "slewtotarget") return R::error(ascom::kNotImplemented, "Only asynchronous slews are supported.");
  if (n == "slewtoaltazasync") {
    double az, alt;
    if (!c.number("Azimuth", az) || !c.number("Altitude", alt)) return c.fail;
    if (az < 0 || az > 360) return R::error(ascom::kInvalidValue, "Azimuth must be 0..360 degrees.");
    if (alt < -90 || alt > 90) return R::error(ascom::kInvalidValue, "Altitude must be -90..90 degrees.");
    if (!ready(out)) return out;
    if (tracking(m.snapshot())) return R::error(ascom::kInvalidOperation, "Turn tracking off for an alt/az slew.");
    motion::Err e = m.gotoAltAz(wrap360(az) * kDeg, alt * kDeg);
    if (e != motion::Err::Ok) return mapErr(e);
    moveRate_[0] = moveRate_[1] = 0;
    startedMotion();
    return R::ok();
  }
  bool slew = n == "slewtocoordinatesasync" || n == "slewtotargetasync";
  bool sync = n == "synctocoordinates" || n == "synctotarget";
  if (slew || sync) {
    double ra, dec;
    if (n == "slewtocoordinatesasync" || n == "synctocoordinates") {
      if (!c.number("RightAscension", ra) || !c.number("Declination", dec)) return c.fail;
      if (ra < 0 || ra >= 24) return R::error(ascom::kInvalidValue, "RightAscension must be 0..24 hours.");
      if (dec < -90 || dec > 90) return R::error(ascom::kInvalidValue, "Declination must be -90..90 degrees.");
    } else {
      if (!haveTargetRa_ || !haveTargetDec_)
        return R::error(ascom::kValueNotSet, "Set TargetRightAscension and TargetDeclination first.");
      ra = targetRaH_;
      dec = targetDecD_;
    }
    if (!ready(out)) return out;
    motion::MountSnapshot s = m.snapshot();
    if (slew) {
      if (!tracking(s)) return R::error(ascom::kInvalidOperation, "Turn tracking on for an RA/Dec slew.");
      motion::Err e = m.gotoApparent(ra * kHourAngle, dec * kDeg, "Alpaca target");
      if (e != motion::Err::Ok) return mapErr(e);
      targetRaH_ = ra;
      targetDecD_ = dec;
      haveTargetRa_ = haveTargetDec_ = true;
      moveRate_[0] = moveRate_[1] = 0;
      startedMotion();
      return R::ok();
    }
    if (m.isSlewing()) return R::error(ascom::kInvalidOperation, "Wait for the slew to finish before syncing.");
    // The model changes; the mount keeps tracking from where the scope points (Mount::setModel).
    motion::Err e = app_.syncApparent(ra * kHourAngle, dec * kDeg, "Alpaca sync");
    if (e != motion::Err::Ok) return mapErr(e);
    targetRaH_ = ra;
    targetDecD_ = dec;
    haveTargetRa_ = haveTargetDec_ = true;
    return R::ok();
  }
  handled = false;
  return R{};
}

}  // namespace dob::proto
