// ASCOM Alpaca: management API and one Telescope device (ITelescopeV3, number 0).
// Pure request -> response logic; the HTTP server feeds it parsed requests.
//
// Conventions (ASCOM): RA in hours, other angles in degrees, coordinates topocentric (JNow), azimuth
// from north through east. Parameter names are case-insensitive in GET query strings and case-sensitive
// in PUT form bodies (Alpaca API v1; ConformU checks both). Bad or missing parameters give HTTP 400;
// device errors come back inside HTTP 200 with an ASCOM error number.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../app/app.h"

namespace dob::proto {

struct AlpacaRequest {
  std::string method;       // "GET", "PUT", ...
  std::string path;         // decoded path, e.g. "/api/v1/telescope/0/rightascension"
  std::string query;        // raw query string
  std::string body;         // raw body (form data for PUT)
  std::string host;         // Host header without the port (for links on the setup page)
};

struct AlpacaResponse {
  int status = 200;
  std::string contentType = "application/json";
  std::string body;
};

// ASCOM error numbers used here.
namespace ascom {
constexpr int kNotImplemented = 0x400;
constexpr int kInvalidValue = 0x401;
constexpr int kValueNotSet = 0x402;
constexpr int kNotConnected = 0x407;
constexpr int kInvalidWhileParked = 0x408;
constexpr int kInvalidOperation = 0x40B;
constexpr int kActionNotImplemented = 0x40C;
constexpr int kDriverError = 0x500;
}  // namespace ascom

// Request parameters with Alpaca's name rules.
class AlpacaParams {
 public:
  AlpacaParams(std::string_view urlEncoded, bool caseSensitive);
  const std::string* get(std::string_view name) const;

 private:
  std::vector<std::pair<std::string, std::string>> kv_;
  bool caseSensitive_;
};

class Alpaca {
 public:
  Alpaca(app::App& app, int webPort, int alpacaPort);
  AlpacaResponse handle(const AlpacaRequest& req);

  // UDP discovery: reply to "alpacadiscovery1".
  static std::string discoveryReply(int alpacaPort);
  static bool isDiscoveryRequest(const char* data, size_t n);

  // ISO 8601 helpers (public for tests).
  static std::string formatUtc(int64_t unixUs);           // yyyy-MM-ddTHH:mm:ss.fffffffZ
  static bool parseUtc(std::string_view s, int64_t& unixUs);
  // Strict number parsing for parameters ("1.5", "-3", "2e-3"; no hex, inf, nan or spaces).
  static bool parseNumber(std::string_view s, double& v);
  static bool parseInteger(std::string_view s, long& v);

 private:
  struct Result;
  struct Ctx;
  Result member(const std::string& name, bool isGet, Ctx& c);
  Result common(const std::string& name, bool isGet, Ctx& c, bool& handled);
  Result methods(const std::string& name, Ctx& c, bool& handled);
  AlpacaResponse management(const AlpacaRequest& req);
  AlpacaResponse setupPage(const AlpacaRequest& req);
  std::string envelope(uint32_t clientTxn, const std::string& value, int err, const std::string& msg);

  motion::Pointing reported(const motion::MountSnapshot& s);
  bool slewing();
  bool tracking(const motion::MountSnapshot& s);
  void startedMotion();
  double guideRateDegPerSec();

  app::App& app_;
  int webPort_, alpacaPort_;
  uint32_t serverTxn_ = 0;
  bool connected_ = false;
  double targetRaH_ = 0, targetDecD_ = 0;
  bool haveTargetRa_ = false, haveTargetDec_ = false;
  int slewSettleS_ = 0;
  double moveRate_[2] = {0, 0};  // MoveAxis rates (deg/s)
  // Values just written, reported until the mount's 20 Hz snapshot has caught up.
  bool trackingCmd_ = false;
  int64_t trackingCmdUs_ = -1;
  int trackRateCmd_ = 0;
  int64_t trackRateCmdUs_ = -1;
  // Slew bookkeeping for Slewing: a slew started here stays "slewing" until the axes have settled.
  bool settling_ = false;
  int64_t doneAtUs_ = 0, settledAtUs_ = 0;
  int64_t pulseUntilUs_ = 0;
};

}  // namespace dob::proto
