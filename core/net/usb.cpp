#include "usb.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace dob::net {

namespace {
constexpr char kHeader[] = "IMPROV";
constexpr size_t kHeaderLen = 6;
constexpr size_t kMaxLine = 4096;
constexpr int64_t kJoinTimeoutUs = 35 * 1000000LL;  // the installer waits 45 s
constexpr int64_t kScanTimeoutUs = 15 * 1000000LL;

enum : uint8_t { kReady = 2, kProvisioning = 3, kProvisioned = 4 };
enum : uint8_t { kNoError = 0, kInvalid = 1, kUnknown = 2, kCannotConnect = 3, kBadHostname = 5 };
enum : uint8_t { kWifi = 1, kState = 2, kInfo = 3, kScan = 4, kHostname = 5, kNetwork = 7 };

const char* const kAllowed[] = {"system.info", "settings.get", "settings.set", "site.set", "time.set", "wifi.status"};

bool validHostname(const std::string& h) {
  if (h.empty() || h.size() > 31 || h.front() == '-' || h.back() == '-') return false;
  return std::all_of(h.begin(), h.end(), [](unsigned char c) { return std::isalnum(c) || c == '-'; });
}

app::WifiConfig wifiConfig(const app::Settings& s) {
  app::WifiConfig c;
  c.apSsid = s.apSsid;
  c.apPass = s.apPass;
  c.apChannel = s.apChannel;
  c.apAlways = s.apAlways;
  c.hostname = s.hostname;
  for (const auto& n : s.sta) c.sta.push_back({n.ssid, n.pass});
  return c;
}
}  // namespace

void UsbPort::feed(const uint8_t* d, size_t n) {
  const int64_t now = app_.hal().monoUs();
  // The rest of a broken packet must not swallow the next one.
  if (!buf_.empty() && now - lastByteUs_ > 1000000 && buf_.compare(0, 1, "I") == 0) buf_.clear();
  lastByteUs_ = now;
  for (size_t i = 0; i < n; i++) byte(d[i]);
}

void UsbPort::byte(uint8_t b) {
  if (skip_) {
    if (b == '\n') skip_ = false;
    return;
  }
  const bool binary = buf_.size() >= kHeaderLen && buf_.compare(0, kHeaderLen, kHeader) == 0;
  if (!binary && (b == '\n' || b == '\r')) {
    line();
    buf_.clear();
    return;
  }
  buf_ += static_cast<char>(b);
  if (binary) {
    if (buf_.size() >= 9 && buf_.size() == 9u + static_cast<uint8_t>(buf_[8]) + 1u) {
      packet();
      buf_.clear();
    }
  } else if (buf_.size() > kMaxLine) {
    buf_.clear();
    skip_ = true;
  }
}

void UsbPort::packet() {
  uint8_t sum = 0;
  for (size_t i = 0; i + 1 < buf_.size(); i++) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(buf_[i]));
  if (sum != static_cast<uint8_t>(buf_.back()) || buf_[6] != 1) return error(kInvalid);
  if (buf_[7] != 3) return;  // only commands come this way
  const std::string data = buf_.substr(9, buf_.size() - 10);
  if (data.size() < 2 || data.size() != 2u + static_cast<uint8_t>(data[1])) return error(kInvalid);
  command(static_cast<uint8_t>(data[0]), data.substr(2));
}

void UsbPort::command(uint8_t cmd, const std::string& data) {
  const app::WifiStatus st = app_.hal().wifiStatus();
  switch (cmd) {
    case kWifi:
      return wifi(data);
    case kState:
      error(kNoError);
      if (joining_) return state(kProvisioning);
      state(st.staConnected ? kProvisioned : kReady);
      if (st.staConnected) result(cmd, {url(st)});
      return;
    case kInfo: {
      error(kNoError);
      return result(cmd, {"Rockerstep", app::kFirmwareVersion, "ESP32", app_.settings().hostname});
    }
    case kScan: {
      error(kNoError);
      bool busy = false;
      app_.hal().wifiScan(true, busy);
      scanning_ = true;
      scanSinceUs_ = app_.hal().monoUs();
      return;
    }
    case kHostname: {
      if (!data.empty()) {
        if (!validHostname(data)) return error(kBadHostname);
        std::string host = data;
        std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
        json::Value w = json::Value::object(), patch = json::Value::object();
        w.set("hostname", host);
        patch.set("wifi", w);
        std::string warnings;
        app_.applySettingsPatch(patch, warnings);
      }
      error(kNoError);
      return result(cmd, {app_.settings().hostname});
    }
    case kNetwork: {
      error(kNoError);
      if (st.staConnected) return result(cmd, {"3", url(st)});  // online + has WiFi
      return result(cmd, {"2"});
    }
    default:
      return error(kUnknown);
  }
}

// Tries the new network alone; it is saved only when it works, so a typing mistake loses nothing.
void UsbPort::wifi(const std::string& d) {
  const size_t sl = d.empty() ? 0 : static_cast<uint8_t>(d[0]);
  if (d.size() < 2 + sl) return error(kInvalid);
  const size_t pl = static_cast<uint8_t>(d[1 + sl]);
  if (d.size() != 2 + sl + pl || sl == 0 || sl > 32 || pl > 64) return error(kInvalid);
  ssid_ = d.substr(1, sl);
  pass_ = d.substr(2 + sl, pl);
  error(kNoError);
  state(kProvisioning);
  app::WifiConfig c = wifiConfig(app_.settings());
  c.sta = {{ssid_, pass_}};
  app_.hal().wifiApply(c);
  joining_ = true;
  joinSinceUs_ = app_.hal().monoUs();
}

void UsbPort::joined(const app::WifiStatus& s) {
  json::Value list = json::Value::array();
  auto add = [&](const std::string& ssid, const std::string& pass) {
    json::Value o = json::Value::object();
    o.set("ssid", ssid);
    o.set("pass", pass);
    list.push(o);
  };
  add(ssid_, pass_);
  for (const auto& n : app_.settings().sta)
    if (n.ssid != ssid_ && list.size() < 3) add(n.ssid, n.pass);
  json::Value w = json::Value::object(), patch = json::Value::object();
  w.set("sta", list);
  patch.set("wifi", w);
  std::string warnings;
  app_.applySettingsPatch(patch, warnings);
  app_.hal().wifiApply(wifiConfig(app_.settings()));  // all networks again, also when nothing new was saved
  app_.log("joined \"%s\" (set over USB)", ssid_.c_str());
  state(kProvisioned);
  result(kWifi, {url(s)});
}

void UsbPort::poll() {
  const int64_t now = app_.hal().monoUs();
  if (joining_ && now - joinSinceUs_ > 1000000) {  // give the old connection time to end
    const app::WifiStatus s = app_.hal().wifiStatus();
    if (s.staConnected && s.staSsid == ssid_) {
      joining_ = false;
      joined(s);
      pass_.clear();
    } else if (now - joinSinceUs_ > kJoinTimeoutUs) {
      joining_ = false;
      pass_.clear();
      app_.hal().wifiApply(wifiConfig(app_.settings()));  // back to the saved networks
      error(kCannotConnect);
      state(kReady);
    }
  }
  if (scanning_) {
    bool busy = false;
    const auto list = app_.hal().wifiScan(false, busy);
    if (busy && now - scanSinceUs_ < kScanTimeoutUs) return;
    scanning_ = false;
    for (const auto& n : list) result(kScan, {n.ssid, std::to_string(n.rssi), n.secure ? "YES" : "NO"});
    result(kScan, {});
  }
}

void UsbPort::line() {
  if (buf_.compare(0, 4, "RPC ") != 0) return;
  std::string err;
  const json::Value req = json::Value::parse(std::string_view(buf_).substr(4), &err);
  json::Value r = json::Value::object();
  r.set("id", req["id"]);
  const std::string& m = req["m"].asStr();
  app::RpcResult res;
  if (!err.empty() || !req.isObject()) {
    res = app::RpcResult::err("BAD_PARAM", "not a valid request");
  } else if (std::none_of(std::begin(kAllowed), std::end(kAllowed), [&](const char* a) { return m == a; })) {
    res = app::RpcResult::err("UNKNOWN_METHOD", "not available over USB");
  } else {
    res = app_.rpc(m, req["a"].isObject() ? req["a"] : json::Value::object(), app::kUsbClient);
  }
  r.set("ok", res.ok);
  if (res.ok) {
    r.set("r", res.value);
  } else {
    r.set("code", res.code);
    r.set("text", res.text);
  }
  out_("\nRPC " + r.dump() + "\n");
}

void UsbPort::send(uint8_t type, const std::string& data) {
  std::string p(kHeader);
  p += '\x01';
  p += static_cast<char>(type);
  p += static_cast<char>(data.size());
  p += data;
  uint8_t sum = 0;
  for (char c : p) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
  p += static_cast<char>(sum);
  // On a line of its own: the reader looks for packets at the start of a line.
  out_("\n" + p + "\n");
}

void UsbPort::result(uint8_t cmd, const std::vector<std::string>& strings) {
  std::string body;
  for (const auto& s : strings) {
    const std::string t = s.substr(0, 120);
    body += static_cast<char>(t.size());
    body += t;
  }
  std::string d;
  d += static_cast<char>(cmd);
  d += static_cast<char>(body.size());
  send(4, d + body);
}

}  // namespace dob::net
