// The USB (serial) port: Improv Wi-Fi and a few settings, for the installer page (site/).
//
// Two kinds of request arrive, and are answered between the log lines:
//   - Improv Serial packets (https://www.improv-wifi.com/serial/): identify the firmware, list networks,
//     join one, hand out the address of the web interface;
//   - text lines `RPC {"id":1,"m":"settings.get","a":{}}`, answered with `RPC {"id":1,"ok":true,"r":...}`.
//     Only harmless methods are allowed here: nothing on this port moves the telescope.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../app/app.h"

namespace dob::net {

class UsbPort {
 public:
  // `out` writes the bytes in one piece (no log text inside them).
  using Out = std::function<void(const std::string& bytes)>;
  UsbPort(app::App& app, Out out) : app_(app), out_(std::move(out)) {}

  void feed(const uint8_t* d, size_t n);
  void poll();  // several times a second: a running scan or a network being joined

 private:
  void byte(uint8_t b);
  void packet();
  void line();
  void command(uint8_t cmd, const std::string& data);
  void wifi(const std::string& data);
  void joined(const app::WifiStatus& s);
  void send(uint8_t type, const std::string& data);
  void state(uint8_t s) { send(1, std::string(1, static_cast<char>(s))); }
  void error(uint8_t e) { send(2, std::string(1, static_cast<char>(e))); }
  void result(uint8_t cmd, const std::vector<std::string>& strings);
  static std::string url(const app::WifiStatus& s) { return "http://" + s.staIp + "/"; }

  app::App& app_;
  Out out_;
  std::string buf_;
  bool skip_ = false;         // too long a line: ignore the rest of it
  int64_t lastByteUs_ = 0;
  bool scanning_ = false;
  int64_t scanSinceUs_ = 0;
  bool joining_ = false;
  int64_t joinSinceUs_ = 0;
  std::string ssid_, pass_;
};

}  // namespace dob::net
