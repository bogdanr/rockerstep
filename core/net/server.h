// Network server: one select() loop on BSD sockets (lwIP on the ESP32, POSIX on Linux) serving
//   - HTTP + WebSocket for the web interface (docs/api.md),
//   - ASCOM Alpaca (HTTP) and its UDP discovery,
//   - LX200 and Basic Encoder over TCP (protocol detected from the first byte),
//   - a captive-portal DNS on the hotspot (optional).
// Runs in a single task; calls into app::App, which is thread-safe.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "../app/app.h"

namespace dob::net {

struct ServerConfig {
  int httpPort = 80;
  int alpacaPort = 11111;
  int lx200PortA = 4030;
  int lx200PortB = 9999;
  int discoveryPort = 32227;   // 0 = off
  int dnsPort = 53;            // 0 = off (simulator)
  uint32_t captiveIpv4 = 0;    // host byte order, e.g. 192.168.4.1; answer for every DNS query
  bool bindLoopbackOnly = false;
  int maxClients = 10;         // TCP clients across all servers (lwIP sockets are scarce)
  int statePeriodMs = 100;     // WebSocket state broadcast
  // Extra RPC methods (simulator controls). Return true if handled.
  std::function<bool(const std::string& method, const json::Value& args, app::RpcResult& out)> rpcHook;
};

class ServerImpl;

class Server {
 public:
  Server(app::App& app, const ServerConfig& cfg);
  ~Server();
  bool start(std::string& err);
  // One loop iteration: waits up to timeoutMs for socket activity, handles it, sends due state messages.
  void poll(int timeoutMs);
  void stop();
  int clientCount() const;

 private:
  std::unique_ptr<ServerImpl> impl_;
};

}  // namespace dob::net
