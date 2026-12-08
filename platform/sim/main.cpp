// rockerstep-sim: the firmware core on Linux, driving the simulated telescope in real time, with the full
// network stack (web interface, WebSocket RPC, Alpaca, LX200, Basic Encoder).
#include <arpa/inet.h>
#include <signal.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "app/app.h"
#include "net/server.h"
#include "sim_hal.h"
#include "sim_rpc.h"
#include "sim_world.h"

using namespace dob;

namespace {

std::atomic<bool> gStop{false};
void onSignal(int) { gStop = true; }

struct Options {
  int http = 8080, alpaca = 11111, lx200 = 4030, lx200b = 9999, discovery = 32227, dns = 0;
  std::string captiveIp = "127.0.0.1";
  bool bindLocal = false;
  std::string store, web, catalog = "data/catalog";
  uint32_t seed = 1;
  int maxClients = 10;
};

void usage() {
  std::printf(
      "usage: rockerstep-sim [options]\n"
      "  --http PORT        web interface and WebSocket (default 8080)\n"
      "  --alpaca PORT      ASCOM Alpaca (default 11111)\n"
      "  --lx200 PORT       LX200 / Basic Encoder (default 4030)\n"
      "  --lx200b PORT      second LX200 / Basic Encoder port (default 9999)\n"
      "  --discovery PORT   Alpaca UDP discovery (default 32227, 0 = off)\n"
      "  --dns PORT         captive-portal DNS (default 0 = off), answering --captive-ip\n"
      "  --captive-ip IP    address the DNS answers with (default 127.0.0.1)\n"
      "  --bind-local       listen on 127.0.0.1 only\n"
      "  --store FILE       keep settings and alignment in this file (default: memory only)\n"
      "  --web DIR          serve the web interface from DIR instead of the embedded copy\n"
      "  --catalog DIR      catalogues for --web (default data/catalog)\n"
      "  --max-clients N    TCP clients at once (default 10)\n"
      "  --seed N           simulator random seed (default 1)\n");
}

bool parseArgs(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto value = [&](const char*& out) {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", a.c_str());
        return false;
      }
      out = argv[++i];
      return true;
    };
    auto port = [&](int& out) {
      const char* v;
      if (!value(v)) return false;
      char* end;
      long p = std::strtol(v, &end, 10);
      if (*end || p < 0 || p > 65535) {
        std::fprintf(stderr, "bad port for %s: %s\n", a.c_str(), v);
        return false;
      }
      out = static_cast<int>(p);
      return true;
    };
    const char* v;
    if (a == "--http") { if (!port(o.http)) return false; }
    else if (a == "--alpaca") { if (!port(o.alpaca)) return false; }
    else if (a == "--lx200") { if (!port(o.lx200)) return false; }
    else if (a == "--lx200b") { if (!port(o.lx200b)) return false; }
    else if (a == "--discovery") { if (!port(o.discovery)) return false; }
    else if (a == "--dns") { if (!port(o.dns)) return false; }
    else if (a == "--captive-ip") { if (!value(v)) return false; o.captiveIp = v; }
    else if (a == "--bind-local") { o.bindLocal = true; }
    else if (a == "--store") { if (!value(v)) return false; o.store = v; }
    else if (a == "--web") { if (!value(v)) return false; o.web = v; }
    else if (a == "--catalog") { if (!value(v)) return false; o.catalog = v; }
    else if (a == "--max-clients") { if (!value(v)) return false; o.maxClients = std::max(1, std::atoi(v)); }
    else if (a == "--seed") {
      if (!value(v)) return false;
      o.seed = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
    }
    else if (a == "--help" || a == "-h") { usage(); std::exit(0); }
    else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return false;
    }
  }
  return true;
}

// Serves the web interface from a directory (fast UI development); catalogues from another one.
bool readFile(const std::string& path, std::string& out) {
  struct stat st;
  if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

std::string fnvEtag(const std::string& data) {
  uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : data) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char b[24];
  std::snprintf(b, sizeof(b), "\"%016llx\"", static_cast<unsigned long long>(h));
  return b;
}

template <typename F>
std::thread periodic(double hz, F fn) {
  return std::thread([hz, fn]() mutable {
    using clk = std::chrono::steady_clock;
    const auto period = std::chrono::duration_cast<clk::duration>(std::chrono::duration<double>(1.0 / hz));
    auto next = clk::now();
    auto last = next;
    while (!gStop) {
      auto now = clk::now();
      double dt = std::chrono::duration<double>(now - last).count();
      last = now;
      if (dt > 0.05) dt = 0.05;  // after a stall, do not jump the world forward
      fn(dt);
      next += period;
      if (next < clk::now() - period * 10) next = clk::now();  // fell far behind: resynchronise
      std::this_thread::sleep_until(next);
    }
  });
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parseArgs(argc, argv, opt)) return 2;
  ::signal(SIGPIPE, SIG_IGN);
  ::signal(SIGINT, onSignal);
  ::signal(SIGTERM, onSignal);

  sim::SimWorld world(opt.seed);
  sim::SimHal hal(world);
  if (!opt.store.empty()) hal.setStoreFile(opt.store);
  app::App app(hal);
  app.begin();
  sim::SimControl control(hal, world, app);

  net::ServerConfig cfg;
  cfg.httpPort = opt.http;
  cfg.alpacaPort = opt.alpaca;
  cfg.lx200PortA = opt.lx200;
  cfg.lx200PortB = opt.lx200b;
  cfg.discoveryPort = opt.discovery;
  cfg.dnsPort = opt.dns;
  in_addr ip;
  cfg.captiveIpv4 = ::inet_pton(AF_INET, opt.captiveIp.c_str(), &ip) == 1 ? ntohl(ip.s_addr) : 0;
  cfg.bindLoopbackOnly = opt.bindLocal;
  cfg.maxClients = opt.maxClients;
  cfg.rpcHook = [&control](const std::string& m, const json::Value& a, app::RpcResult& out) {
    return control.rpc(m, a, out);
  };
  if (!opt.web.empty()) {
    std::string web = opt.web, cat = opt.catalog;
    cfg.fileHook = [web, cat](const std::string& path, net::StaticFile& f) {
      std::string file = path.rfind("/cat/", 0) == 0 ? cat + path.substr(4) : web + path;
      if (!readFile(file, f.data)) return false;
      f.mime = net::mimeType(path);
      f.etag = fnvEtag(f.data);
      return true;
    };
  }
  net::Server server(app, cfg);
  std::string err;
  if (!server.start(err)) {
    std::fprintf(stderr, "rockerstep-sim: %s\n", err.c_str());
    return 1;
  }

  std::thread motion = periodic(500.0, [&](double dt) {
    control.tick(dt);
    hal.advance(dt);
    app.motionTick();
  });
  std::thread planner = periodic(20.0, [&](double) { app.plannerTick(); });
  std::thread aux = periodic(10.0, [&](double) { app.auxTick(); });

  std::printf("rockerstep-sim %s ready: http=%d alpaca=%d lx200=%d lx200b=%d discovery=%d dns=%d%s%s\n",
              app::kFirmwareVersion, opt.http, opt.alpaca, opt.lx200, opt.lx200b, opt.discovery, opt.dns,
              opt.web.empty() ? "" : " web=", opt.web.c_str());
  std::printf("open http://%s:%d/\n", opt.bindLocal ? "127.0.0.1" : "localhost", opt.http);
  std::fflush(stdout);

  bool rebootSeen = false;
  while (!gStop) {
    server.poll(10);
    if (hal.rebootRequested() && !rebootSeen) {
      rebootSeen = true;
      std::printf("rockerstep-sim: the firmware asked for a restart (ignored by the simulator)\n");
      std::fflush(stdout);
    }
  }
  server.stop();
  motion.join();
  planner.join();
  aux.join();
  std::printf("rockerstep-sim: stopped\n");
  return 0;
}
