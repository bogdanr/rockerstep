// The USB port: Improv Serial packets and RPC lines, as the installer page sends them.
#include "net/usb.h"
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;

namespace {
struct Packet {
  int type = 0;
  std::string data;
};

struct Usb {
  sim::SimRunner& r;
  std::string out;
  net::UsbPort port;
  explicit Usb(sim::SimRunner& run) : r(run), port(run.app, [this](const std::string& b) { out += b; }) {}

  void feed(const std::string& s) { port.feed(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
  static std::string make(int type, const std::string& data) {
    std::string p = "IMPROV\x01";
    p += static_cast<char>(type);
    p += static_cast<char>(data.size());
    p += data;
    uint8_t sum = 0;
    for (char c : p) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
    return p + static_cast<char>(sum) + "\n";
  }
  void command(int cmd, const std::string& data = "") {
    std::string d;
    d += static_cast<char>(cmd);
    d += static_cast<char>(data.size());
    feed(make(3, d + data));
  }
  // Reads what was sent like the installer does: packets start at the beginning of a line.
  std::vector<Packet> packets() {
    std::vector<Packet> v;
    size_t i = 0;
    while (i < out.size()) {
      if (out.compare(i, 6, "IMPROV") == 0 && i + 9 < out.size()) {
        size_t n = static_cast<uint8_t>(out[i + 8]);
        CHECK(i + 10 + n <= out.size());
        uint8_t sum = 0;
        for (size_t k = i; k < i + 9 + n; k++) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(out[k]));
        CHECK(sum == static_cast<uint8_t>(out[i + 9 + n]));
        v.push_back({static_cast<uint8_t>(out[i + 7]), out.substr(i + 9, n)});
        i += 10 + n;
      } else {
        i = out.find('\n', i);
        if (i == std::string::npos) break;
        i++;
      }
    }
    out.clear();
    return v;
  }
  void run(double s) {
    for (double t = 0; t < s; t += 0.1) {
      r.run(0.1);
      port.poll();
    }
  }
};

std::vector<std::string> strings(const Packet& p) {
  std::vector<std::string> v;
  for (size_t i = 2; i < p.data.size(); i += 1 + static_cast<uint8_t>(p.data[i]))
    v.push_back(p.data.substr(i + 1, static_cast<uint8_t>(p.data[i])));
  return v;
}
std::string wifiData(const std::string& ssid, const std::string& pass) {
  std::string d;
  d += static_cast<char>(ssid.size());
  d += ssid;
  d += static_cast<char>(pass.size());
  return d + pass;
}
}  // namespace

TEST("usb: Improv identifies the firmware, lists networks and joins one") {
  sim::SimRunner r(41);
  Usb u(r);
  u.run(0.5);
  u.command(2);
  auto p = u.packets();
  CHECK(p.size() == 2 && p[0].type == 2 && p[1].type == 1 && p[1].data == "\x02");  // no error, ready
  u.command(3);
  p = u.packets();
  CHECK(p.size() == 2 && p[1].type == 4);
  auto info = strings(p[1]);
  CHECK(info.size() == 4);
  CHECK_EQ_STR(info[0], "Rockerstep");
  CHECK_EQ_STR(info[1], app::kFirmwareVersion);
  CHECK_EQ_STR(info[2], "ESP32");
  u.command(4);
  u.packets();
  u.run(3);
  p = u.packets();
  CHECK(p.size() == 4);  // three networks, then the empty end marker
  CHECK_EQ_STR(strings(p[0])[0], "HomeNetwork");
  CHECK_EQ_STR(strings(p[2])[2], "NO");
  CHECK(strings(p[3]).empty());
  // A wrong password: an error after a while, and nothing is saved.
  u.command(1, wifiData("Neighbour", "wrong"));
  p = u.packets();
  CHECK(p.size() == 2 && p[1].type == 1 && p[1].data == "\x03");
  u.run(40);
  p = u.packets();
  CHECK(p.size() == 2 && p[0].type == 2 && p[0].data == "\x03" && p[1].data == "\x02");
  CHECK(r.app.settings().sta.empty());
  // The right one. The password has a newline byte's value as its length (10).
  u.command(1, wifiData("HomeNetwork", "0123456789"));
  u.run(3);
  p = u.packets();
  CHECK(p.size() == 4 && p[2].type == 1 && p[2].data == "\x04" && p[3].type == 4);
  CHECK_EQ_STR(strings(p[3])[0], "http://127.0.0.1/");
  CHECK(r.app.settings().sta.size() == 1 && r.app.settings().sta[0].pass == "0123456789");
  // A failed attempt keeps the network that works.
  u.command(1, wifiData("Neighbour", "wrong"));
  u.run(40);
  CHECK(r.app.settings().sta.size() == 1 && r.hal.wifiStatus().staSsid == "HomeNetwork");
  u.packets();
  u.command(7);
  CHECK_EQ_STR(strings(u.packets()[1])[0], "3");
  u.command(5, "Big-Dob");
  CHECK_EQ_STR(strings(u.packets()[1])[0], "big-dob");
  u.command(5, "no spaces");
  p = u.packets();
  CHECK(p.size() == 1 && p[0].data == "\x05");
  u.command(99);
  CHECK(u.packets()[0].data == "\x02");
}

TEST("usb: broken packets, noise and long lines do no harm") {
  sim::SimRunner r(42);
  Usb u(r);
  u.run(0.2);
  std::string bad = Usb::make(3, std::string("\x02\x00", 2));
  bad[bad.size() - 2] ^= 1;
  u.feed(bad);
  auto p = u.packets();
  CHECK(p.size() == 1 && p[0].type == 2 && p[0].data == "\x01");
  u.feed("IMPROV\x01\x03\x20half a packet");
  r.run(1.5);
  u.command(2);
  CHECK(u.packets().size() == 2);
  u.feed(std::string(20000, 'x') + "\n");
  u.feed("hello\r\nIMPROVISE\n");
  r.run(1.5);
  u.command(2);
  CHECK(u.packets().size() == 2);
  // Every byte value split at every place.
  std::string all;
  for (int i = 0; i < 700; i++) all += static_cast<char>((i * 73 + 11) & 0xFF);
  for (char c : all) u.feed(std::string(1, c));
  u.feed("\n");
  r.run(1.5);
  u.out.clear();
  u.command(2);
  CHECK(u.packets().size() >= 2);
}

TEST("usb: RPC lines read and change settings, and cannot move the telescope") {
  sim::SimRunner r(43);
  Usb u(r);
  auto rpc = [&](const std::string& line) {
    u.out.clear();
    u.feed("RPC " + line + "\n");
    CHECK(u.out.compare(0, 5, "\nRPC ") == 0 && u.out.back() == '\n');
    return json::Value::parse(std::string_view(u.out).substr(5));
  };
  json::Value v = rpc(R"({"id":7,"m":"settings.get"})");
  CHECK(v["ok"].asBool() && v["id"].asInt() == 7 && v["r"]["axes"].size() == 2);
  v = rpc(R"({"id":8,"m":"site.set","a":{"lat":45.8,"lon":24.15,"name":"Home"}})");
  CHECK(v["ok"].asBool());
  CHECK_NEAR(r.app.settings().lat, 45.8, 1e-6);
  for (const char* m : {"mount.jog", "mount.goto", "wizard.move", "system.factoryReset", "mount.drives"})
    CHECK_EQ_STR(rpc(std::string("{\"id\":1,\"m\":\"") + m + "\"}")["code"].asStr(), "UNKNOWN_METHOD");
  CHECK_EQ_STR(rpc("{oops")["code"].asStr(), "BAD_PARAM");
}
