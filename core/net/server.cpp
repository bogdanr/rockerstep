// The network server: one select() loop, non-blocking sockets, bounded buffers. See server.h.
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

#include "../proto/alpaca.h"
#include "../proto/basicenc.h"
#include "../proto/lx200.h"
#include "assets.h"
#include "dns.h"
#include "http.h"
#include "sha1.h"
#include "ws.h"

namespace dob::net {

namespace {

constexpr size_t kMaxHead = 8192;               // request line + headers
constexpr size_t kMaxBody = 65536;              // buffered request bodies (settings restore, Alpaca forms)
constexpr size_t kMaxWsMessage = 65536;
constexpr size_t kStateDropBytes = 32 * 1024;   // skip state broadcasts for a client this far behind
constexpr size_t kReadPauseBytes = 64 * 1024;   // stop reading from a client that does not read its replies
constexpr int64_t kKeepAliveUs = 5000000;       // idle keep-alive HTTP connections
constexpr int64_t kRequestTimeoutUs = 15000000; // a request (head or body) that stops arriving
constexpr int64_t kUploadTimeoutUs = 30000000;  // firmware upload that stops arriving
constexpr int64_t kStallUs = 30000000;          // unsent data and no progress: the client is gone
constexpr int64_t kLxIdleUs = 300000000;        // LX200 / Basic Encoder client silent for 5 minutes

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

enum class Kind : uint8_t { Web, Alpaca, Ws, Lx };

struct OutSeg {
  std::string own;
  const uint8_t* ext = nullptr;  // static data (embedded assets in flash): sent without copying
  size_t extLen = 0;
  size_t off = 0;
  size_t size() const { return ext ? extLen : own.size(); }
  const char* data() const { return ext ? reinterpret_cast<const char*>(ext) : own.data(); }
};

struct Conn {
  int fd = -1;
  int id = 0;
  Kind kind = Kind::Web;
  uint32_t localIp = 0;  // host byte order
  int localPort = 0;
  int64_t lastRecvUs = 0, lastProgressUs = 0, lastActivityUs = 0;
  RequestReader reader{kMaxHead, kMaxBody};
  std::deque<OutSeg> out;
  size_t outBytes = 0;
  bool closeAfterSend = false;  // close once the queue is empty
  bool readShut = false;        // ignore further input
  bool dead = false;            // closed; removed at the end of the poll
  // Firmware upload in progress on this connection.
  bool ota = false, otaOk = true;
  std::string otaErr;
  HttpRequest otaReq;
  // WebSocket.
  std::unique_ptr<ws::Decoder> wsDec;
  std::string wsIn;
  int droppedStates = 0;
  // LX200 / Basic Encoder.
  bool lxDetected = false;
  std::unique_ptr<proto::Lx200> lx;
  std::unique_ptr<proto::BasicEncoder> be;
};

struct Resp {
  int status = 200;
  std::string type;     // Content-Type; empty = none
  std::string headers;  // extra lines, each ending in \r\n
  std::string body;
  const uint8_t* ext = nullptr;
  size_t extLen = 0;
  bool close = false;
};

bool isOtaUpload(const HttpRequest& r) { return r.method == "POST" && r.path == "/api/ota"; }

void setNonBlocking(int fd) {
  int fl = ::fcntl(fd, F_GETFL, 0);
  if (fl >= 0) ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

std::string ipString(uint32_t ip) {
  char b[20];
  // uint32_t is unsigned long on xtensa: cast for %u.
  unsigned a0 = static_cast<unsigned>((ip >> 24) & 255), a1 = static_cast<unsigned>((ip >> 16) & 255);
  unsigned a2 = static_cast<unsigned>((ip >> 8) & 255), a3 = static_cast<unsigned>(ip & 255);
  std::snprintf(b, sizeof(b), "%u.%u.%u.%u", a0, a1, a2, a3);
  return b;
}

// Host header without the port, lower case.
std::string hostOnly(const HttpRequest& req) {
  const std::string* h = req.header("host");
  if (!h) return {};
  std::string s = toLower(*h);
  if (!s.empty() && s[0] == '[') {  // IPv6 literal
    size_t e = s.find(']');
    return e == std::string::npos ? s : s.substr(0, e + 1);
  }
  size_t colon = s.find(':');
  return colon == std::string::npos ? s : s.substr(0, colon);
}

const char* const kProbePaths[] = {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                                   "/connecttest.txt", "/ncsi.txt", "/canonical.html", "/success.txt"};

}  // namespace

const char* mimeType(std::string_view p) {
  size_t dot = p.rfind('.');
  if (dot == std::string_view::npos) return "application/octet-stream";
  std::string e = toLower(p.substr(dot + 1));
  if (e == "html" || e == "htm") return "text/html; charset=utf-8";
  if (e == "js" || e == "mjs") return "text/javascript; charset=utf-8";
  if (e == "css") return "text/css; charset=utf-8";
  if (e == "json" || e == "map") return "application/json";
  if (e == "webmanifest") return "application/manifest+json";
  if (e == "svg") return "image/svg+xml";
  if (e == "png") return "image/png";
  if (e == "jpg" || e == "jpeg") return "image/jpeg";
  if (e == "gif") return "image/gif";
  if (e == "webp") return "image/webp";
  if (e == "ico") return "image/x-icon";
  if (e == "woff2") return "font/woff2";
  if (e == "woff") return "font/woff";
  if (e == "txt") return "text/plain; charset=utf-8";
  if (e == "csv") return "text/csv; charset=utf-8";
  if (e == "mp4") return "video/mp4";
  if (e == "webm") return "video/webm";
  if (e == "wasm") return "application/wasm";
  return "application/octet-stream";
}

// ---------------------------------------------------------------- implementation

class ServerImpl {
 public:
  ServerImpl(app::App& app, const ServerConfig& cfg)
      : app_(app), cfg_(cfg), alpaca_(app, cfg.httpPort, cfg.alpacaPort) {}
  ~ServerImpl() { stop(); }

  bool start(std::string& err);
  void poll(int timeoutMs);
  void stop();
  int clientCount() const { return clients_.load(std::memory_order_relaxed); }

 private:
  int openListener(int port, bool tcp, std::string& err);
  void acceptOn(int lfd, Kind kind, int64_t now);
  bool closeIdleHttp();
  int activeCount() const;
  bool crowded() const { return activeCount() + 2 > cfg_.maxClients; }

  void readConn(Conn& c, int64_t now);
  void onData(Conn& c, const char* p, size_t n);
  void flush(Conn& c, int64_t now);
  void closeConn(Conn& c);
  void queue(Conn& c, std::string s);
  void queueExt(Conn& c, const uint8_t* d, size_t n);
  void send(Conn& c, const HttpRequest* req, Resp& r);
  void sendJson(Conn& c, const HttpRequest* req, int status, std::string body, bool close = false);
  void sweep(int64_t now);

  // HTTP
  void processHttp(Conn& c);
  void handleWeb(Conn& c, HttpRequest& req);
  void handleAlpaca(Conn& c, HttpRequest& req);
  bool serveStatic(Conn& c, const HttpRequest& req, const std::string& path);
  void captiveRedirect(Conn& c, const HttpRequest& req);
  bool foreignHost(const Conn& c, const HttpRequest& req, const app::Settings& s) const;
  void startOta(Conn& c, HttpRequest& req);
  void finishOta(Conn& c);

  // WebSocket
  void upgrade(Conn& c, const HttpRequest& req);
  void processWs(Conn& c);
  void wsSend(Conn& c, uint8_t opcode, std::string_view payload);
  void wsClose(Conn& c, uint16_t code, const char* reason);
  void handleRpc(Conn& c, const std::string& text);
  void broadcastState(int64_t now);

  // LX200 / Basic Encoder
  void onLxData(Conn& c, const char* p, size_t n);

  // UDP
  void serveDiscovery();
  void serveDns();

  app::App& app_;
  ServerConfig cfg_;
  proto::Alpaca alpaca_;
  bool started_ = false;
  bool simulator_ = false;
  int webFd_ = -1, alpacaFd_ = -1, lxFdA_ = -1, lxFdB_ = -1, discFd_ = -1, dnsFd_ = -1;
  std::vector<std::unique_ptr<Conn>> conns_;
  int nextId_ = 1;
  int64_t nextStateUs_ = 0;
  int64_t acceptPausedUntilUs_ = 0;
  int refused_ = 0;
  std::atomic<int> clients_{0};
  char rx_[4096];
};

int ServerImpl::openListener(int port, bool tcp, std::string& err) {
  int fd = ::socket(AF_INET, tcp ? SOCK_STREAM : SOCK_DGRAM, 0);
  if (fd < 0) {
    err = "socket(): " + std::string(std::strerror(errno));
    return -1;
  }
  int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));  // may be unsupported (lwIP without SO_REUSE)
  if (!tcp) ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
  sockaddr_in a;
  std::memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<uint16_t>(port));
  a.sin_addr.s_addr = htonl(cfg_.bindLoopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
  if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) {
    err = std::string(tcp ? "TCP" : "UDP") + " port " + std::to_string(port) + ": " + std::strerror(errno);
    ::close(fd);
    return -1;
  }
  if (tcp && ::listen(fd, 8) < 0) {
    err = "listen on port " + std::to_string(port) + ": " + std::strerror(errno);
    ::close(fd);
    return -1;
  }
  setNonBlocking(fd);
  return fd;
}

bool ServerImpl::start(std::string& err) {
  if (started_) return true;
  simulator_ = app_.hal().sysInfo().simulator;
  struct L {
    int port;
    bool tcp;
    int* fd;
  };
  L ls[] = {{cfg_.httpPort, true, &webFd_},       {cfg_.alpacaPort, true, &alpacaFd_},
            {cfg_.lx200PortA, true, &lxFdA_},     {cfg_.lx200PortB, true, &lxFdB_},
            {cfg_.discoveryPort, false, &discFd_}, {cfg_.dnsPort, false, &dnsFd_}};
  for (L& l : ls) {
    if (l.port <= 0) continue;
    if (l.fd == &dnsFd_ && cfg_.captiveIpv4 == 0) {
      app_.log("captive DNS not started: no address to answer with");
      continue;
    }
    *l.fd = openListener(l.port, l.tcp, err);
    if (*l.fd < 0) {
      for (L& o : ls)
        if (*o.fd >= 0) {
          ::close(*o.fd);
          *o.fd = -1;
        }
      app_.log("network start failed: %s", err.c_str());
      return false;
    }
  }
  started_ = true;
  nextStateUs_ = app_.hal().monoUs();
  app_.log("network up: web %d, alpaca %d, lx200 %d/%d, discovery %d, dns %d", cfg_.httpPort, cfg_.alpacaPort,
           cfg_.lx200PortA, cfg_.lx200PortB, cfg_.discoveryPort, dnsFd_ >= 0 ? cfg_.dnsPort : 0);
  return true;
}

void ServerImpl::stop() {
  for (auto& c : conns_) closeConn(*c);
  for (auto& c : conns_)
    if (c->fd >= 0) ::close(c->fd);
  conns_.clear();
  for (int* fd : {&webFd_, &alpacaFd_, &lxFdA_, &lxFdB_, &discFd_, &dnsFd_}) {
    if (*fd >= 0) ::close(*fd);
    *fd = -1;
  }
  started_ = false;
  clients_ = 0;
}

int ServerImpl::activeCount() const {
  int n = 0;
  for (const auto& c : conns_)
    if (!c->dead) n++;
  return n;
}

// ---------------------------------------------------------------- loop

void ServerImpl::poll(int timeoutMs) {
  if (!started_) return;
  int64_t now = app_.hal().monoUs();
  fd_set rd, wr;
  FD_ZERO(&rd);
  FD_ZERO(&wr);
  int maxFd = -1;
  auto add = [&](int fd, fd_set* s) {
    if (fd < 0 || fd >= FD_SETSIZE) return;
    FD_SET(fd, s);
    if (fd > maxFd) maxFd = fd;
  };
  const bool acceptOk = now >= acceptPausedUntilUs_;
  if (acceptOk) {
    add(webFd_, &rd);
    add(alpacaFd_, &rd);
    add(lxFdA_, &rd);
    add(lxFdB_, &rd);
  }
  add(discFd_, &rd);
  add(dnsFd_, &rd);
  bool haveWs = false;
  for (auto& c : conns_) {
    if (c->dead) continue;
    if (!c->readShut && c->outBytes < kReadPauseBytes) add(c->fd, &rd);
    if (c->outBytes > 0) add(c->fd, &wr);
    if (c->kind == Kind::Ws) haveWs = true;
  }
  int64_t waitUs = static_cast<int64_t>(timeoutMs) * 1000;
  if (haveWs) waitUs = std::min(waitUs, std::max<int64_t>(0, nextStateUs_ - now));
  if (!acceptOk) waitUs = std::min(waitUs, acceptPausedUntilUs_ - now);
  if (waitUs < 0) waitUs = 0;
  timeval tv;
  tv.tv_sec = static_cast<long>(waitUs / 1000000);
  tv.tv_usec = static_cast<long>(waitUs % 1000000);
  int n = ::select(maxFd + 1, &rd, &wr, nullptr, &tv);
  now = app_.hal().monoUs();
  if (n < 0) {
    if (errno != EINTR) {
      FD_ZERO(&rd);
      FD_ZERO(&wr);
    }
    n = 0;
  }

  // Existing clients first (new ones are accepted afterwards, so no stale readiness applies to them).
  const size_t count = conns_.size();
  for (size_t i = 0; i < count; i++) {
    Conn& c = *conns_[i];
    if (c.dead) continue;
    if (n > 0 && FD_ISSET(c.fd, &rd)) readConn(c, now);
    if (!c.dead && c.outBytes > 0) flush(c, now);
  }
  if (n > 0) {
    if (discFd_ >= 0 && FD_ISSET(discFd_, &rd)) serveDiscovery();
    if (dnsFd_ >= 0 && FD_ISSET(dnsFd_, &rd)) serveDns();
    if (acceptOk) {
      if (webFd_ >= 0 && FD_ISSET(webFd_, &rd)) acceptOn(webFd_, Kind::Web, now);
      if (alpacaFd_ >= 0 && FD_ISSET(alpacaFd_, &rd)) acceptOn(alpacaFd_, Kind::Alpaca, now);
      if (lxFdA_ >= 0 && FD_ISSET(lxFdA_, &rd)) acceptOn(lxFdA_, Kind::Lx, now);
      if (lxFdB_ >= 0 && FD_ISSET(lxFdB_, &rd)) acceptOn(lxFdB_, Kind::Lx, now);
    }
  }
  if (now >= nextStateUs_) {
    broadcastState(now);
    nextStateUs_ = now + static_cast<int64_t>(std::max(10, cfg_.statePeriodMs)) * 1000;
  }
  sweep(now);
  // Remove closed connections.
  for (auto it = conns_.begin(); it != conns_.end();) {
    if ((*it)->dead) {
      if ((*it)->fd >= 0) ::close((*it)->fd);
      it = conns_.erase(it);
    } else {
      ++it;
    }
  }
  clients_.store(static_cast<int>(conns_.size()), std::memory_order_relaxed);
}

void ServerImpl::acceptOn(int lfd, Kind kind, int64_t now) {
  for (int k = 0; k < 4; k++) {
    sockaddr_in peer;
    socklen_t len = sizeof(peer);
    int fd = ::accept(lfd, reinterpret_cast<sockaddr*>(&peer), &len);
    if (fd < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED) return;
      // Out of sockets (lwIP has only a few): free an idle keep-alive connection, or wait a moment.
      if (!closeIdleHttp()) acceptPausedUntilUs_ = now + 200000;
      return;
    }
    if (fd >= FD_SETSIZE) {
      ::close(fd);
      continue;
    }
    if (activeCount() >= cfg_.maxClients && !closeIdleHttp()) {
      ::close(fd);
      if (refused_++ % 50 == 0) app_.log("too many clients: connection refused");
      continue;
    }
    setNonBlocking(fd);
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    ::setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
#if defined(TCP_KEEPIDLE) && defined(TCP_KEEPINTVL) && defined(TCP_KEEPCNT)
    int idle = 60, intvl = 10, cnt = 3;
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
    ::setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
#endif
    auto c = std::make_unique<Conn>();
    c->fd = fd;
    c->id = nextId_++;
    c->kind = kind;
    c->lastRecvUs = c->lastProgressUs = c->lastActivityUs = now;
    sockaddr_in local;
    socklen_t ll = sizeof(local);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&local), &ll) == 0) {
      c->localIp = ntohl(local.sin_addr.s_addr);
      c->localPort = ntohs(local.sin_port);
    }
    if (kind == Kind::Web) c->reader.setStreamPredicate(isOtaUpload);
    conns_.push_back(std::move(c));
  }
}

bool ServerImpl::closeIdleHttp() {
  Conn* best = nullptr;
  for (auto& c : conns_) {
    if (c->dead || (c->kind != Kind::Web && c->kind != Kind::Alpaca)) continue;
    if (c->reader.midRequest() || c->outBytes > 0 || c->ota) continue;
    if (!best || c->lastActivityUs < best->lastActivityUs) best = c.get();
  }
  if (!best) return false;
  closeConn(*best);
  return true;
}

void ServerImpl::readConn(Conn& c, int64_t now) {
  // LX200 clients send short commands: small reads keep the reply volume per read small too.
  const size_t chunk = c.kind == Kind::Lx ? 256 : sizeof(rx_);
  for (int round = 0; round < 8; round++) {
    if (c.dead || c.readShut || c.outBytes >= kReadPauseBytes) return;
    ssize_t r = ::recv(c.fd, rx_, chunk, 0);
    if (r > 0) {
      c.lastRecvUs = c.lastActivityUs = now;
      onData(c, rx_, static_cast<size_t>(r));
      if (static_cast<size_t>(r) < chunk) return;
      continue;
    }
    if (r == 0) {  // peer closed (or half-closed): finish sending what is queued, then close
      if (c.outBytes > 0) {
        c.readShut = true;
        c.closeAfterSend = true;
      } else {
        closeConn(c);
      }
      return;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
    closeConn(c);
    return;
  }
}

void ServerImpl::onData(Conn& c, const char* p, size_t n) {
  switch (c.kind) {
    case Kind::Web:
    case Kind::Alpaca:
      c.reader.append(p, n);
      processHttp(c);
      break;
    case Kind::Ws:
      c.wsIn.append(p, n);
      processWs(c);
      break;
    case Kind::Lx:
      onLxData(c, p, n);
      break;
  }
}

void ServerImpl::queue(Conn& c, std::string s) {
  if (s.empty() || c.dead) return;
  c.outBytes += s.size();
  OutSeg seg;
  seg.own = std::move(s);
  c.out.push_back(std::move(seg));
}

void ServerImpl::queueExt(Conn& c, const uint8_t* d, size_t n) {
  if (n == 0 || c.dead) return;
  c.outBytes += n;
  OutSeg seg;
  seg.ext = d;
  seg.extLen = n;
  c.out.push_back(std::move(seg));
}

void ServerImpl::flush(Conn& c, int64_t now) {
  while (!c.out.empty() && !c.dead) {
    OutSeg& s = c.out.front();
    size_t left = s.size() - s.off;
    ssize_t w = ::send(c.fd, s.data() + s.off, left, kSendFlags);
    if (w > 0) {
      s.off += static_cast<size_t>(w);
      c.outBytes -= static_cast<size_t>(w);
      c.lastProgressUs = c.lastActivityUs = now;
      if (s.off >= s.size()) c.out.pop_front();
      continue;
    }
    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
    closeConn(c);
    return;
  }
  if (c.out.empty() && c.closeAfterSend) closeConn(c);
}

void ServerImpl::closeConn(Conn& c) {
  if (c.dead) return;
  c.dead = true;
  if (c.kind == Kind::Ws) app_.clientGone(c.id);
  if (c.lx) c.lx->disconnected();
  if (c.ota) {
    app_.otaAbort();
    app_.log("firmware upload interrupted");
    c.ota = false;
  }
  c.out.clear();
  c.outBytes = 0;
  // The descriptor is closed at the end of poll(), so its number is not reused within this iteration.
}

void ServerImpl::sweep(int64_t now) {
  for (auto& cp : conns_) {
    Conn& c = *cp;
    if (c.dead) continue;
    if (c.outBytes > 0 && now - c.lastProgressUs > kStallUs) {
      closeConn(c);  // the client stopped reading
      continue;
    }
    switch (c.kind) {
      case Kind::Web:
      case Kind::Alpaca:
        if (c.ota) {
          if (now - c.lastRecvUs > kUploadTimeoutUs) closeConn(c);
        } else if (c.reader.midRequest()) {
          if (now - c.lastRecvUs > kRequestTimeoutUs) closeConn(c);
        } else if (c.outBytes == 0 && now - c.lastActivityUs > kKeepAliveUs) {
          closeConn(c);
        }
        break;
      case Kind::Ws:
        break;
      case Kind::Lx:
        if (now - c.lastRecvUs > kLxIdleUs) closeConn(c);
        break;
    }
  }
}

// ---------------------------------------------------------------- HTTP

void ServerImpl::send(Conn& c, const HttpRequest* req, Resp& r) {
  bool keep = req && req->wantsKeepAlive() && !r.close && !crowded();
  std::string h = "HTTP/1.1 " + std::to_string(r.status) + " " + httpReason(r.status) + "\r\n";
  const bool noBody = r.status == 204 || r.status == 304;
  const size_t len = r.ext ? r.extLen : r.body.size();
  if (!r.type.empty() && !noBody) h += "Content-Type: " + r.type + "\r\n";
  if (!noBody) h += "Content-Length: " + std::to_string(len) + "\r\n";
  h += r.headers;
  h += keep ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
  queue(c, std::move(h));
  if (!noBody && !(req && req->method == "HEAD")) {
    if (r.ext) queueExt(c, r.ext, r.extLen);
    else queue(c, std::move(r.body));
  }
  if (!keep) {
    c.readShut = true;
    c.closeAfterSend = true;
  }
}

void ServerImpl::sendJson(Conn& c, const HttpRequest* req, int status, std::string body, bool close) {
  Resp r;
  r.status = status;
  r.type = "application/json";
  r.headers = "Cache-Control: no-store\r\n";
  r.body = std::move(body);
  r.close = close;
  send(c, req, r);
}

void ServerImpl::processHttp(Conn& c) {
  while (!c.dead && !c.readShut) {
    if (c.ota) {
      std::string chunk;
      while (c.reader.takeStream(chunk, 4096) > 0) {
        if (!c.otaOk) continue;  // drain the body of a refused upload, then reply
        std::string err;
        if (!app_.otaWrite(reinterpret_cast<const uint8_t*>(chunk.data()), chunk.size(), err)) {
          c.otaOk = false;
          c.otaErr = err;
        }
      }
      if (c.reader.streamRemaining() > 0) return;
      finishOta(c);
      continue;
    }
    HttpRequest req;
    RequestReader::Event ev = c.reader.next(req);
    if (ev == RequestReader::Event::NeedMore) {
      if (c.reader.takeExpectContinue()) queue(c, "HTTP/1.1 100 Continue\r\n\r\n");
      return;
    }
    if (ev == RequestReader::Event::Error) {
      int st = c.reader.errorStatus();
      Resp r;
      r.status = st;
      r.type = "text/plain; charset=utf-8";
      r.body = c.reader.errorText() + "\n";
      r.close = true;
      send(c, nullptr, r);
      return;
    }
    if (ev == RequestReader::Event::StreamStart) {
      startOta(c, req);
      continue;
    }
    if (c.kind == Kind::Alpaca) {
      handleAlpaca(c, req);
    } else {
      handleWeb(c, req);
    }
    if (c.kind == Kind::Ws) {  // upgraded: what follows the request are WebSocket frames
      c.wsIn = c.reader.takeRemaining();
      processWs(c);
      return;
    }
  }
}

bool ServerImpl::foreignHost(const Conn& c, const HttpRequest& req, const app::Settings& s) const {
  std::string h = hostOnly(req);
  if (h.empty()) return false;
  if (h == ipString(c.localIp) || h == "localhost" || h == "rockerstep" || h == "rockerstep.local") return false;
  if (cfg_.captiveIpv4 && h == ipString(cfg_.captiveIpv4)) return false;
  if (h == s.hostname || h == s.hostname + ".local") return false;
  return true;
}

void ServerImpl::captiveRedirect(Conn& c, const HttpRequest& req) {
  uint32_t ip = c.localIp ? c.localIp : cfg_.captiveIpv4;
  std::string url = "http://" + ipString(ip);
  if (c.localPort && c.localPort != 80) url += ":" + std::to_string(c.localPort);
  url += "/";
  Resp r;
  r.status = 302;
  r.type = "text/html; charset=utf-8";
  r.headers = "Location: " + url + "\r\nCache-Control: no-store\r\n";
  r.body = "<html><body><a href=\"" + url + "\">Telescope</a></body></html>";
  send(c, &req, r);
}

bool ServerImpl::serveStatic(Conn& c, const HttpRequest& req, const std::string& path) {
  StaticFile file;
  const Asset* asset = nullptr;
  bool fromHook = cfg_.fileHook && cfg_.fileHook(path, file);
  if (!fromHook) {
    asset = findAsset(path);
    if (!asset) return false;
  }
  std::string etag = fromHook ? file.etag : (asset->etag ? asset->etag : "");
  bool immutable = fromHook ? file.immutable : asset->immutable;
  bool gzip = fromHook ? file.gzip : asset->gzip;
  Resp r;
  r.headers = immutable ? "Cache-Control: public, max-age=31536000, immutable\r\n" : "Cache-Control: no-cache\r\n";
  if (!etag.empty()) r.headers += "ETag: " + etag + "\r\n";
  if (gzip) r.headers += "Content-Encoding: gzip\r\n";
  r.headers += "Vary: Accept-Encoding\r\n";
  const std::string* inm = req.header("if-none-match");
  if (inm && !etag.empty()) {
    // If-None-Match: a list of entity tags (possibly weak), or "*".
    std::string_view v = *inm;
    bool match = v == "*";
    while (!match && !v.empty()) {
      size_t comma = v.find(',');
      std::string_view t = v.substr(0, comma);
      while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
      while (!t.empty() && t.back() == ' ') t.remove_suffix(1);
      if (t.substr(0, 2) == "W/") t.remove_prefix(2);
      if (t == etag) match = true;
      if (comma == std::string_view::npos) break;
      v.remove_prefix(comma + 1);
    }
    if (match) {
      r.status = 304;
      send(c, &req, r);
      return true;
    }
  }
  r.status = 200;
  if (fromHook) {
    r.type = file.mime.empty() ? mimeType(path) : file.mime;
    r.body = std::move(file.data);
  } else {
    r.type = asset->mime;
    r.ext = asset->data;
    r.extLen = asset->size;
  }
  send(c, &req, r);
  return true;
}

void ServerImpl::handleWeb(Conn& c, HttpRequest& req) {
  const std::string& p = req.path;
  const bool get = req.method == "GET" || req.method == "HEAD";
  auto plain = [&](int status, const std::string& text, const char* extra = "") {
    Resp r;
    r.status = status;
    r.type = "text/plain; charset=utf-8";
    r.headers = extra;
    r.body = text;
    send(c, &req, r);
  };

  if (p == "/ws") {
    upgrade(c, req);
    return;
  }

  // Captive-portal probes from phones and laptops.
  for (const char* probe : kProbePaths) {
    if (p != probe || !get) continue;
    if (!app_.settings().setupDone) {
      captiveRedirect(c, req);
      return;
    }
    Resp r;
    r.headers = "Cache-Control: no-store\r\n";
    if (p == "/generate_204" || p == "/gen_204") {
      r.status = 204;
    } else if (p == "/connecttest.txt") {
      r.type = "text/plain";
      r.body = "Microsoft Connect Test";
    } else if (p == "/ncsi.txt") {
      r.type = "text/plain";
      r.body = "Microsoft NCSI";
    } else if (p == "/success.txt") {
      r.type = "text/plain";
      r.body = "success\n";
    } else if (p == "/canonical.html") {
      r.type = "text/html";
      r.body = "<meta http-equiv=\"refresh\" content=\"0;url=https://support.mozilla.org/kb/captive-portal\"/>";
    } else {
      r.type = "text/html";
      r.body = "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>";
    }
    send(c, &req, r);
    return;
  }

  // API.
  if (p == "/api/settings.json") {
    if (!get) return plain(405, "Use GET\n", "Allow: GET\r\n");
    Resp r;
    r.type = "application/json";
    r.headers = "Content-Disposition: attachment; filename=\"telescope-settings.json\"\r\nCache-Control: no-store\r\n";
    r.body = app_.exportSettings();
    send(c, &req, r);
    return;
  }
  if (p == "/api/settings") {
    if (req.method != "POST") return plain(405, "Use POST\n", "Allow: POST\r\n");
    std::string err;
    if (app_.importSettings(req.body, err)) {
      sendJson(c, &req, 200, "{\"ok\":true}");
    } else {
      std::string b = "{\"ok\":false,\"error\":";
      json::appendQuoted(b, err);
      sendJson(c, &req, 400, b + "}");
    }
    return;
  }
  if (p == "/api/ota") return plain(405, "Use POST with the firmware image as the body\n", "Allow: POST\r\n");
  if (p == "/api/log.txt" && get) {
    Resp r;
    r.type = "text/plain; charset=utf-8";
    r.headers = "Cache-Control: no-store\r\n";
    r.body = app_.logText();
    send(c, &req, r);
    return;
  }
  if (p == "/api/telemetry.csv" && get) {
    Resp r;
    r.type = "text/csv; charset=utf-8";
    r.headers = "Cache-Control: no-store\r\nContent-Disposition: attachment; filename=\"telemetry.csv\"\r\n";
    r.body = app_.telemetryCsv();
    send(c, &req, r);
    return;
  }
  if (p == "/api/diag" && get) {
    sendJson(c, &req, 200, app_.diagnostics().dump());
    return;
  }

  // Static files.
  if (get) {
    bool traversal = p.find("..") != std::string::npos || p.find('\\') != std::string::npos;
    if (!traversal && serveStatic(c, req, p == "/" ? std::string("/index.html") : p)) return;
    // During first setup, any page of any other site leads to the telescope (captive portal).
    if (foreignHost(c, req, app_.settings()) && !app_.settings().setupDone) {
      captiveRedirect(c, req);
      return;
    }
    return plain(404, "Not found\n");
  }
  return plain(405, "Method not allowed\n", "Allow: GET, HEAD, POST\r\n");
}

void ServerImpl::handleAlpaca(Conn& c, HttpRequest& req) {
  proto::AlpacaRequest ar;
  ar.method = req.method;
  ar.path = req.path;
  ar.query = req.query;
  ar.body = std::move(req.body);
  ar.host = hostOnly(req);
  if (ar.host.empty()) ar.host = ipString(c.localIp);
  proto::AlpacaResponse a = alpaca_.handle(ar);
  Resp r;
  r.status = a.status;
  r.type = a.contentType;
  r.body = std::move(a.body);
  send(c, &req, r);
}

void ServerImpl::startOta(Conn& c, HttpRequest& req) {
  c.ota = true;
  c.otaOk = true;
  c.otaErr.clear();
  c.otaReq = req;
  c.otaReq.headers.clear();
  if (!req.header("content-length") || req.contentLength == 0) {
    c.ota = false;
    sendJson(c, &req, 411, "{\"ok\":false,\"error\":\"Content-Length (the image size) is required\"}", true);
    return;
  }
  std::string err;
  if (!app_.otaBegin(req.contentLength, err)) {
    c.otaOk = false;
    c.otaErr = err.empty() ? "update refused" : err;
    if (req.headerHasToken("expect", "100-continue")) {
      // The client waits for our go-ahead: refuse now instead of receiving the whole image.
      c.ota = false;
      std::string b = "{\"ok\":false,\"error\":";
      json::appendQuoted(b, c.otaErr);
      sendJson(c, &req, 400, b + "}", true);
      return;
    }
  } else if (req.headerHasToken("expect", "100-continue")) {
    queue(c, "HTTP/1.1 100 Continue\r\n\r\n");
  }
  // Keep-alive preference of the request, for the reply at the end.
  if (!req.wantsKeepAlive()) c.otaReq.headers.emplace_back("connection", "close");
}

void ServerImpl::finishOta(Conn& c) {
  c.ota = false;
  std::string err = c.otaErr;
  bool ok = c.otaOk && app_.otaEnd(err);
  if (ok) {
    sendJson(c, &c.otaReq, 200, "{\"ok\":true}");
  } else {
    if (err.empty()) err = "update failed";
    std::string b = "{\"ok\":false,\"error\":";
    json::appendQuoted(b, err);
    sendJson(c, &c.otaReq, 400, b + "}");
  }
}

// ---------------------------------------------------------------- WebSocket

void ServerImpl::upgrade(Conn& c, const HttpRequest& req) {
  auto fail = [&](int status, const char* text, const char* extra) {
    Resp r;
    r.status = status;
    r.type = "text/plain; charset=utf-8";
    r.headers = extra;
    r.body = text;
    r.close = true;
    send(c, &req, r);
  };
  if (req.method != "GET" || !req.headerHasToken("upgrade", "websocket") ||
      !req.headerHasToken("connection", "upgrade"))
    return fail(426, "WebSocket upgrade required\n", "Upgrade: websocket\r\n");
  const std::string* ver = req.header("sec-websocket-version");
  if (!ver || *ver != "13") return fail(426, "WebSocket version 13 required\n", "Sec-WebSocket-Version: 13\r\n");
  const std::string* key = req.header("sec-websocket-key");
  std::string raw;
  if (!key || !base64Decode(*key, raw) || raw.size() != 16) return fail(400, "Bad Sec-WebSocket-Key\n", "");
  queue(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
               wsAcceptKey(*key) + "\r\n\r\n");
  c.kind = Kind::Ws;
  c.wsDec = std::make_unique<ws::Decoder>(kMaxWsMessage, true);
  std::string hello = std::string("{\"t\":\"hello\",\"fw\":\"") + app::kFirmwareVersion + "\",\"sim\":" +
                      (simulator_ ? "true" : "false") + "}";
  wsSend(c, ws::kText, hello);
  wsSend(c, ws::kText, app_.stateJson());
}

void ServerImpl::wsSend(Conn& c, uint8_t opcode, std::string_view payload) {
  std::string f;
  f.reserve(payload.size() + 10);
  ws::appendFrame(f, opcode, payload);
  queue(c, std::move(f));
}

void ServerImpl::wsClose(Conn& c, uint16_t code, const char* reason) {
  std::string f;
  ws::appendClose(f, code, reason);
  queue(c, std::move(f));
  c.readShut = true;
  c.closeAfterSend = true;
}

void ServerImpl::processWs(Conn& c) {
  std::string payload;
  while (!c.dead && !c.readShut) {
    ws::Decoder::Event ev = c.wsDec->next(c.wsIn, payload);
    switch (ev) {
      case ws::Decoder::Event::NeedMore:
        return;
      case ws::Decoder::Event::Text:
        handleRpc(c, payload);
        break;
      case ws::Decoder::Event::Binary:
        wsClose(c, 1003, "binary messages are not supported");
        return;
      case ws::Decoder::Event::Ping:
        wsSend(c, ws::kPong, payload);
        break;
      case ws::Decoder::Event::Pong:
        break;
      case ws::Decoder::Event::Close:
        wsClose(c, c.wsDec->closeCode() == 1005 ? 1000 : c.wsDec->closeCode(), "");
        return;
      case ws::Decoder::Event::Error:
        wsClose(c, c.wsDec->errorCode(), c.wsDec->errorText());
        return;
    }
  }
}

void ServerImpl::handleRpc(Conn& c, const std::string& text) {
  static const json::Value kNoArgs = json::Value::object();
  std::string err;
  json::Value msg = json::Value::parse(text, &err);
  std::string out = "{\"t\":\"res\",\"id\":";
  const json::Value* id = msg.isObject() ? msg.find("id") : nullptr;
  out += id ? id->dump() : "null";
  auto fail = [&](const char* code, const std::string& t) {
    out += ",\"ok\":false,\"code\":";
    json::appendQuoted(out, code);
    out += ",\"text\":";
    json::appendQuoted(out, t);
    out += "}";
    wsSend(c, ws::kText, out);
  };
  if (!err.empty() || !msg.isObject())
    return fail("BAD_PARAM", "Invalid request: " + (err.empty() ? "not an object" : err));
  const std::string& method = msg["m"].asStr();
  if (method.empty()) return fail("BAD_PARAM", "Invalid request: \"m\" (the method name) is missing");
  const json::Value& a = msg["a"];
  const json::Value& args = a.isObject() ? a : kNoArgs;
  app::RpcResult r;
  bool handled = cfg_.rpcHook && cfg_.rpcHook(method, args, r);
  if (!handled) r = app_.rpc(method, args, c.id);
  if (!r.ok) return fail(r.code.c_str(), r.text);
  out += ",\"ok\":true,\"r\":";
  r.value.dumpTo(out);
  out += "}";
  wsSend(c, ws::kText, out);
}

void ServerImpl::broadcastState(int64_t now) {
  bool any = false;
  for (auto& c : conns_)
    if (!c->dead && !c->readShut && c->kind == Kind::Ws) any = true;
  if (!any) return;
  std::string frame;
  ws::appendFrame(frame, ws::kText, app_.stateJson());
  for (auto& cp : conns_) {
    Conn& c = *cp;
    if (c.dead || c.readShut || c.kind != Kind::Ws) continue;
    if (c.outBytes > kStateDropBytes) {
      c.droppedStates++;  // this client is not keeping up: skip, it gets the next one
      continue;
    }
    queue(c, frame);
    flush(c, now);
  }
}

// ---------------------------------------------------------------- LX200 / Basic Encoder

void ServerImpl::onLxData(Conn& c, const char* p, size_t n) {
  if (!c.lxDetected) {
    size_t i = 0;
    while (i < n && static_cast<unsigned char>(p[i]) <= 0x20 && p[i] != 0x06) i++;  // skip blanks before the first byte
    if (i == n) return;
    char first = p[i];
    if (first != ':' && first != '#' && first != 0x06 && std::strchr("QHVRZIPT", first)) {
      c.be = std::make_unique<proto::BasicEncoder>(app_);
    } else {
      c.lx = std::make_unique<proto::Lx200>(app_);
    }
    c.lxDetected = true;
    p += i;
    n -= i;
  }
  std::string out;
  if (c.lx) c.lx->feed(p, n, out);
  else c.be->feed(p, n, out);
  queue(c, std::move(out));
}

// ---------------------------------------------------------------- UDP

void ServerImpl::serveDiscovery() {
  char b[256];
  for (int k = 0; k < 8; k++) {
    sockaddr_in from;
    socklen_t fl = sizeof(from);
    ssize_t n = ::recvfrom(discFd_, b, sizeof(b), 0, reinterpret_cast<sockaddr*>(&from), &fl);
    if (n < 0) return;
    if (!proto::Alpaca::isDiscoveryRequest(b, static_cast<size_t>(n))) continue;
    std::string r = proto::Alpaca::discoveryReply(cfg_.alpacaPort);
    ::sendto(discFd_, r.data(), r.size(), 0, reinterpret_cast<sockaddr*>(&from), fl);
  }
}

void ServerImpl::serveDns() {
  uint8_t b[512];
  for (int k = 0; k < 8; k++) {
    sockaddr_in from;
    socklen_t fl = sizeof(from);
    ssize_t n = ::recvfrom(dnsFd_, b, sizeof(b), 0, reinterpret_cast<sockaddr*>(&from), &fl);
    if (n < 0) return;
    std::string r;
    if (captiveDnsReply(b, static_cast<size_t>(n), cfg_.captiveIpv4, r))
      ::sendto(dnsFd_, r.data(), r.size(), 0, reinterpret_cast<sockaddr*>(&from), fl);
  }
}

// ---------------------------------------------------------------- Server

Server::Server(app::App& app, const ServerConfig& cfg) : impl_(std::make_unique<ServerImpl>(app, cfg)) {}
Server::~Server() = default;
bool Server::start(std::string& err) { return impl_->start(err); }
void Server::poll(int timeoutMs) { impl_->poll(timeoutMs); }
void Server::stop() { impl_->stop(); }
int Server::clientCount() const { return impl_->clientCount(); }

}  // namespace dob::net
