// The firmware core with the simulated telescope, compiled to WebAssembly for the demo page
// (site/demo). site/demo/telescope.js calls these functions in place of a WebSocket.
#include <emscripten/emscripten.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "app/app.h"
#include "astro/astro.h"
#include "sim_hal.h"
#include "sim_rpc.h"
#include "sim_world.h"

using namespace dob;

namespace {

struct Demo {
  int64_t now = 1000000;
  int64_t ticks = 0;
  sim::SimWorld world{1};
  sim::SimHal hal{world, &now};
  app::App app{hal};
  sim::SimControl control{hal, world, app};

  void run(double seconds) {
    const int64_t end = now + static_cast<int64_t>(seconds * 1e6);
    while (now < end) {
      now += 2000;
      ticks++;
      control.tick(0.002);
      hal.advance(0.002);
      app.motionTick();
      if (ticks % 25 == 0) app.plannerTick();
      if (ticks % 50 == 0) app.auxTick();
    }
  }
  app::RpcResult rpc(const std::string& m, const json::Value& a) {
    app::RpcResult r;
    if (!control.rpc(m, a, r)) r = app.rpc(m, a, 1);
    return r;
  }
  app::RpcResult rpc(const char* m, const char* a) { return rpc(m, json::Value::parse(a)); }
};

Demo* gDemo = nullptr;
std::string gOut;  // the last returned text; valid until the next call

const char* give(std::string s) {
  gOut = std::move(s);
  return gOut.c_str();
}

struct Star {
  const char* name;
  double ra, dec;  // J2000 degrees
};
const Star kStars[] = {{"Vega", 279.2347, 38.7837},      {"Capella", 79.1723, 45.9980},    {"Arcturus", 213.9153, 19.1824},
                       {"Deneb", 310.3580, 45.2803},     {"Aldebaran", 68.9802, 16.5093},  {"Regulus", 152.0930, 11.9672},
                       {"Altair", 297.6958, 8.8683},     {"Dubhe", 165.9320, 61.7510},     {"Procyon", 114.8255, 5.2250},
                       {"Alpheratz", 2.0969, 29.0904},   {"Pollux", 116.3290, 28.0262},    {"Spica", 201.2983, -11.1613},
                       {"Achernar", 24.4285, -57.2368},  {"Canopus", 95.9880, -52.6957},   {"Rigil Kent", 219.9021, -60.8340},
                       {"Fomalhaut", 344.4127, -29.6222}, {"Sirius", 101.2872, -16.7161},  {"Antares", 247.3519, -26.4320}};

// Points the telescope at up to three bright stars well apart and aligns on them, as a user would.
void align() {
  std::vector<Vec3> used;
  gDemo->rpc("mount.drives", R"({"on":false})");
  for (const Star& s : kStars) {
    if (used.size() == 3) break;
    const int64_t utc = gDemo->app.utcNow();
    const Vec3 h = model::observedVector(gDemo->world.site, utc, s.ra * kDeg, s.dec * kDeg);
    double az, alt;
    anglesFromVec(h, az, alt);
    if (alt < 22 * kDeg || alt > 72 * kDeg) continue;
    if (std::any_of(used.begin(), used.end(), [&](const Vec3& u) { return angleBetween(u, h) < 30 * kDeg; })) continue;
    gDemo->world.pointAt(s.ra * kDeg, s.dec * kDeg, utc);
    gDemo->run(0.4);
    char buf[128];
    std::snprintf(buf, sizeof(buf), R"({"ra":%f,"dec":%f,"name":"%s"})", s.ra, s.dec, s.name);
    gDemo->rpc("align.add", buf);
    used.push_back(h);
  }
  gDemo->rpc("mount.drives", R"({"on":true})");
  gDemo->run(3);
}

}  // namespace

extern "C" {

// Switches the telescope on: set up and aligned, at this time (ms since 1970, UTC) and place.
EMSCRIPTEN_KEEPALIVE void demo_begin(double utcMs, int tzMin, double lat, double lon) {
  delete gDemo;
  gDemo = new Demo;
  gDemo->app.begin();
  gDemo->world.site.lat = lat * kDeg;
  gDemo->world.site.lon = lon * kDeg;
  char buf[256];
  std::snprintf(buf, sizeof(buf), R"({"utcMs":%.0f,"tzMin":%d})", utcMs, tzMin);
  gDemo->rpc("time.set", buf);
  std::snprintf(buf, sizeof(buf), R"({"lat":%f,"lon":%f,"elev":80,"name":"Demo site"})", lat, lon);
  gDemo->rpc("site.set", buf);
  gDemo->rpc("settings.set",
             R"({"setupDone":true,"axes":[{},{"limits":true,"rangeMeasured":true,"limitMin":0,"limitMax":88}]})");
  gDemo->world.axis[1] = 0;  // level the tube, as the setup wizard asks
  gDemo->run(0.5);
  gDemo->rpc("wizard.setZero", R"({"axis":1,"angle":0})");
  align();
}

EMSCRIPTEN_KEEPALIVE void demo_step(double seconds) {
  if (gDemo) gDemo->run(seconds);
}

EMSCRIPTEN_KEEPALIVE const char* demo_state() { return give(gDemo ? gDemo->app.stateJson() : "{}"); }

EMSCRIPTEN_KEEPALIVE const char* demo_version() { return app::kFirmwareVersion; }

// {"id":1,"m":"...","a":{...}} -> {"t":"res","id":1,"ok":true,"r":...}, as on the WebSocket (docs/api.md).
EMSCRIPTEN_KEEPALIVE const char* demo_rpc(const char* text) {
  const json::Value req = json::Value::parse(text);
  json::Value r = json::Value::object();
  r.set("t", "res");
  r.set("id", req["id"]);
  app::RpcResult res = gDemo->rpc(req["m"].asStr(), req["a"].isObject() ? req["a"] : json::Value::object());
  r.set("ok", res.ok);
  if (res.ok) {
    r.set("r", res.value);
  } else {
    r.set("code", res.code);
    r.set("text", res.text);
  }
  return give(r.dump());
}

// The downloads of the web interface.
EMSCRIPTEN_KEEPALIVE const char* demo_file(const char* path) {
  const std::string p = path;
  if (p == "/api/settings.json") return give(gDemo->app.exportSettings());
  if (p == "/api/log.txt") return give(gDemo->app.logText());
  if (p == "/api/telemetry.csv") return give(gDemo->app.telemetryCsv());
  return give("");
}

}  // extern "C"
