// Network layer: SHA-1/base64, WebSocket framing, HTTP request parsing, Alpaca parameters, captive DNS,
// and the server itself over loopback sockets against the simulated telescope.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <functional>
#include <string>

#include "net/dns.h"
#include "net/http.h"
#include "net/server.h"
#include "net/sha1.h"
#include "net/ws.h"
#include "proto/alpaca.h"
#include "sim_rpc.h"
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace dob::net;

namespace {

std::string hex(const uint8_t* d, size_t n) {
  static const char* k = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) {
    s += k[d[i] >> 4];
    s += k[d[i] & 15];
  }
  return s;
}

std::string sha1Hex(const std::string& s) {
  uint8_t d[20];
  sha1(s.data(), s.size(), d);
  return hex(d, 20);
}

// Feeds bytes and collects every complete request.
std::vector<HttpRequest> readAll(RequestReader& r, const std::string& bytes, size_t step, bool* error = nullptr) {
  std::vector<HttpRequest> out;
  for (size_t i = 0; i < bytes.size(); i += step) {
    r.append(bytes.data() + i, std::min(step, bytes.size() - i));
    while (true) {
      HttpRequest req;
      auto ev = r.next(req);
      if (ev == RequestReader::Event::Request) {
        out.push_back(req);
        continue;
      }
      if (ev == RequestReader::Event::Error && error) *error = true;
      break;
    }
  }
  return out;
}

}  // namespace

// ---------------------------------------------------------------- SHA-1, base64, handshake

TEST("net: SHA-1 matches the RFC 3174 test vectors") {
  CHECK_EQ_STR(sha1Hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK_EQ_STR(sha1Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
               "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  CHECK_EQ_STR(sha1Hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  std::string rep;
  for (int i = 0; i < 10; i++) rep += "0123456701234567012345670123456701234567012345670123456701234567";
  CHECK_EQ_STR(sha1Hex(rep), "dea356a2cddd90c7a7ecedc5ebb563934f460452");
  // One million 'a', fed in odd-sized pieces.
  Sha1 s;
  std::string chunk(997, 'a');
  size_t left = 1000000;
  while (left) {
    size_t n = std::min(left, chunk.size());
    s.update(chunk.data(), n);
    left -= n;
  }
  uint8_t d[20];
  s.final(d);
  CHECK_EQ_STR(hex(d, 20), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST("net: base64 round trips the RFC 4648 vectors and rejects bad input") {
  const char* plain[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
  const char* enc[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
  for (int i = 0; i < 7; i++) {
    CHECK_EQ_STR(base64Encode(reinterpret_cast<const uint8_t*>(plain[i]), std::strlen(plain[i])), enc[i]);
    std::string out;
    CHECK(base64Decode(enc[i], out));
    CHECK_EQ_STR(out, plain[i]);
  }
  std::string out;
  CHECK(!base64Decode("Zm9", out));
  CHECK(!base64Decode("Zm=v", out));
  CHECK(!base64Decode("Z===", out));
  CHECK(!base64Decode("Zm9v!A==", out));
  CHECK(!base64Decode("Zg==Zg==", out));
}

TEST("net: WebSocket accept key matches the RFC 6455 example") {
  CHECK_EQ_STR(wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

// ---------------------------------------------------------------- WebSocket frames

TEST("net: WebSocket frames encode and decode (RFC 6455 examples, masking, long lengths)") {
  std::string f;
  ws::appendFrame(f, ws::kText, "Hello");
  CHECK(f == std::string("\x81\x05Hello", 7));
  // Masked "Hello" from RFC 6455 section 5.7.
  const uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
  std::string m;
  ws::appendMaskedFrame(m, ws::kText, "Hello", mask);
  CHECK(m == std::string("\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58", 11));
  ws::Decoder dec;
  std::string payload;
  CHECK(dec.next(m, payload) == ws::Decoder::Event::Text);
  CHECK_EQ_STR(payload, "Hello");
  CHECK(m.empty());

  // 16-bit length (256 bytes), delivered one byte at a time.
  std::string big(256, 'x'), in, all;
  ws::appendMaskedFrame(all, ws::kText, big, mask);
  CHECK(static_cast<uint8_t>(all[1]) == (0x80 | 126));
  ws::Decoder d2;
  ws::Decoder::Event ev = ws::Decoder::Event::NeedMore;
  for (char c : all) {
    in += c;
    ev = d2.next(in, payload);
    if (ev != ws::Decoder::Event::NeedMore) break;
  }
  CHECK(ev == ws::Decoder::Event::Text);
  CHECK(payload == big);

  // 64-bit length (70000 bytes) with a larger limit; server-side encoding uses 127 too.
  std::string huge(70000, 'y'), hf;
  ws::appendMaskedFrame(hf, ws::kBinary, huge, mask);
  CHECK(static_cast<uint8_t>(hf[1]) == (0x80 | 127));
  ws::Decoder d3(100000);
  CHECK(d3.next(hf, payload) == ws::Decoder::Event::Binary);
  CHECK(payload == huge);
  std::string sf;
  ws::appendFrame(sf, ws::kText, huge);
  CHECK(static_cast<uint8_t>(sf[1]) == 127 && sf.size() == huge.size() + 10);
}

TEST("net: WebSocket fragments are reassembled; control frames may come in between") {
  const uint8_t mask[4] = {1, 2, 3, 4};
  std::string s;
  ws::appendMaskedFrame(s, ws::kText, "Hel", mask, false);
  ws::appendMaskedFrame(s, ws::kPing, "p", mask);
  ws::appendMaskedFrame(s, ws::kContinuation, "lo", mask, true);
  ws::appendMaskedFrame(s, ws::kClose, std::string("\x03\xe9", 2) + "bye", mask);
  ws::Decoder d;
  std::string p;
  CHECK(d.next(s, p) == ws::Decoder::Event::Ping);
  CHECK_EQ_STR(p, "p");
  CHECK(d.next(s, p) == ws::Decoder::Event::Text);
  CHECK_EQ_STR(p, "Hello");
  CHECK(d.next(s, p) == ws::Decoder::Event::Close);
  CHECK(d.closeCode() == 1001);
  CHECK_EQ_STR(p, "bye");
}

TEST("net: WebSocket protocol errors are detected") {
  const uint8_t mask[4] = {9, 9, 9, 9};
  std::string p;
  {
    std::string s;
    ws::appendFrame(s, ws::kText, "unmasked");
    ws::Decoder d;
    CHECK(d.next(s, p) == ws::Decoder::Event::Error && d.errorCode() == 1002);
  }
  {
    // Too big: rejected from the header, before the payload arrives.
    std::string s;
    ws::appendMaskedFrame(s, ws::kText, std::string(2000, 'a'), mask);
    s.resize(20);
    ws::Decoder d(1000);
    CHECK(d.next(s, p) == ws::Decoder::Event::Error && d.errorCode() == 1009);
  }
  {
    std::string s;
    ws::appendMaskedFrame(s, ws::kContinuation, "x", mask);
    ws::Decoder d;
    CHECK(d.next(s, p) == ws::Decoder::Event::Error && d.errorCode() == 1002);
  }
  {
    std::string s;
    ws::appendMaskedFrame(s, ws::kPing, std::string(126, 'a'), mask);
    ws::Decoder d;
    CHECK(d.next(s, p) == ws::Decoder::Event::Error && d.errorCode() == 1002);
  }
  {
    std::string s;
    ws::appendMaskedFrame(s, ws::kText, "\xff\xfe", mask);
    ws::Decoder d;
    CHECK(d.next(s, p) == ws::Decoder::Event::Error && d.errorCode() == 1007);
  }
  {
    std::string s("\xc1\x80\0\0\0\0", 6);  // RSV1 set
    ws::Decoder d;
    CHECK(d.next(s, p) == ws::Decoder::Event::Error);
  }
  CHECK(ws::validUtf8("plain ascii and \xc3\xa9\xe2\x82\xac\xf0\x9f\x94\xad"));
  CHECK(!ws::validUtf8("\xc0\xaf"));        // overlong '/'
  CHECK(!ws::validUtf8("\xed\xa0\x80"));    // surrogate
  CHECK(!ws::validUtf8("\xe2\x82"));        // truncated
}

// ---------------------------------------------------------------- HTTP requests

TEST("net: HTTP requests split across reads and pipelined") {
  std::string two =
      "GET /a%20b/c?x=1&y=%41 HTTP/1.1\r\nHost: rockerstep.local\r\nX-Thing:  spaced value  \r\n\r\n"
      "POST /api/settings HTTP/1.1\r\nContent-Length: 11\r\nConnection: close\r\n\r\nhello world";
  for (size_t step : {size_t(1), size_t(3), size_t(7), two.size()}) {
    RequestReader r;
    auto reqs = readAll(r, two, step);
    CHECK(reqs.size() == 2);
    if (reqs.size() != 2) continue;
    CHECK_EQ_STR(reqs[0].method, "GET");
    CHECK_EQ_STR(reqs[0].path, "/a b/c");
    CHECK_EQ_STR(reqs[0].query, "x=1&y=%41");
    CHECK(reqs[0].header("host") && *reqs[0].header("host") == "rockerstep.local");
    CHECK(reqs[0].header("x-thing") && *reqs[0].header("x-thing") == "spaced value");
    CHECK(reqs[0].wantsKeepAlive());
    CHECK_EQ_STR(reqs[1].body, "hello world");
    CHECK(!reqs[1].wantsKeepAlive());
    CHECK(!r.midRequest());
  }
  // HTTP/1.0 keeps the connection only when asked; LF-only line ends and blank lines are tolerated.
  RequestReader r;
  auto reqs = readAll(r, "\r\nGET / HTTP/1.0\n\nGET / HTTP/1.0\nConnection: Keep-Alive\n\n", 5);
  CHECK(reqs.size() == 2);
  if (reqs.size() == 2) {
    CHECK(!reqs[0].wantsKeepAlive());
    CHECK(reqs[1].wantsKeepAlive());
  }
  // Absolute-form target (proxies).
  RequestReader r2;
  reqs = readAll(r2, "GET http://example.com/x/y?z HTTP/1.1\r\n\r\n", 100);
  CHECK(reqs.size() == 1 && reqs[0].path == "/x/y" && reqs[0].query == "z");
}

TEST("net: HTTP errors: bad request line, bad header, oversize head, body too large, chunked, version") {
  struct Case {
    const char* text;
    int status;
  };
  const Case cases[] = {
      {"GARBAGE\r\n\r\n", 400},
      {"GET  / HTTP/1.1\r\n\r\n", 400},
      {"GET / HTTP/1.1\r\nNoColonHere\r\n\r\n", 400},
      {"GET / HTTP/1.1\r\nBad Name: x\r\n\r\n", 400},
      {"GET / HTTP/1.1\r\n folded\r\n\r\n", 400},
      {"GET nopath HTTP/1.1\r\n\r\n", 400},
      {"GET /%zz HTTP/1.1\r\n\r\n", 400},
      {"GET /%00 HTTP/1.1\r\n\r\n", 400},
      {"GET / HTTP/2.0\r\n\r\n", 505},
      {"GET / FTP/1.1\r\n\r\n", 400},
      {"POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", 501},
      {"POST / HTTP/1.1\r\nContent-Length: 12x\r\n\r\n", 400},
      {"POST / HTTP/1.1\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\n", 400},
      {"POST / HTTP/1.1\r\nContent-Length: 100000\r\n\r\n", 413},
  };
  for (const Case& c : cases) {
    RequestReader r(8192, 65536);
    bool err = false;
    readAll(r, c.text, 4, &err);
    CHECK_MSG(err && r.errorStatus() == c.status, std::string("case: ") + c.text);
  }
  // Oversize head, detected before the end of the head arrives.
  RequestReader r(1024, 1024);
  bool err = false;
  readAll(r, "GET / HTTP/1.1\r\nX: " + std::string(2000, 'a'), 64, &err);
  CHECK(err && r.errorStatus() == 431);
  // After an error, nothing more comes out.
  HttpRequest q;
  r.append("GET / HTTP/1.1\r\n\r\n", 18);
  CHECK(r.next(q) == RequestReader::Event::Error);
}

TEST("net: HTTP streamed body (firmware upload) and Expect: 100-continue") {
  RequestReader r;
  r.setStreamPredicate([](const HttpRequest& q) { return q.path == "/api/ota"; });
  std::string head = "POST /api/ota HTTP/1.1\r\nContent-Length: 10\r\n\r\n";
  r.append(head.data(), head.size());
  r.append("01234", 5);
  HttpRequest q;
  CHECK(r.next(q) == RequestReader::Event::StreamStart);
  CHECK(q.contentLength == 10);
  std::string chunk, body;
  while (r.takeStream(chunk, 3) > 0) body += chunk;
  CHECK(r.streamRemaining() == 5);
  CHECK(r.next(q) == RequestReader::Event::NeedMore);
  r.append("56789GET /next HTTP/1.1\r\n\r\n", 27);
  while (r.takeStream(chunk, 3) > 0) body += chunk;
  CHECK_EQ_STR(body, "0123456789");
  CHECK(r.next(q) == RequestReader::Event::Request);
  CHECK_EQ_STR(q.path, "/next");

  RequestReader e;
  std::string h = "POST /api/settings HTTP/1.1\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n";
  e.append(h.data(), h.size());
  CHECK(e.next(q) == RequestReader::Event::NeedMore);
  CHECK(e.takeExpectContinue());
  CHECK(!e.takeExpectContinue());
  e.append("body", 4);
  CHECK(e.next(q) == RequestReader::Event::Request);
  CHECK_EQ_STR(q.body, "body");
}

TEST("net: URL and form decoding, Alpaca parameter name rules") {
  std::string out;
  CHECK(percentDecode("a%2Fb+c", out, true) && out == "a/b c");
  CHECK(percentDecode("a+b", out, false) && out == "a+b");
  CHECK(!percentDecode("bad%2", out, true));
  CHECK(!percentDecode("bad%g1", out, true));
  std::vector<std::pair<std::string, std::string>> kv;
  parseUrlEncoded("ClientID=1&ClientTransactionID=22&Name=a+b%26c&&=x&flag&bad=%zz", kv);
  CHECK(kv.size() == 4);
  if (kv.size() == 4) {
    CHECK(kv[2].first == "Name" && kv[2].second == "a b&c");
    CHECK(kv[3].first == "flag" && kv[3].second.empty());
  }
  // GET: names are case-insensitive; PUT (form body): case-sensitive.
  proto::AlpacaParams get("clienttransactionid=5&RIGHTASCENSION=1.5", false);
  CHECK(get.get("ClientTransactionID") && *get.get("ClientTransactionID") == "5");
  CHECK(get.get("RightAscension") && *get.get("RightAscension") == "1.5");
  proto::AlpacaParams put("clienttransactionid=5&RightAscension=1.5", true);
  CHECK(put.get("ClientTransactionID") == nullptr);
  CHECK(put.get("RightAscension") != nullptr);
  double v;
  long l;
  CHECK(proto::Alpaca::parseNumber("1.5", v) && v == 1.5);
  CHECK(proto::Alpaca::parseNumber("-2e-3", v) && v == -0.002);
  CHECK(proto::Alpaca::parseNumber("12", v) && v == 12);
  CHECK(!proto::Alpaca::parseNumber("", v));
  CHECK(!proto::Alpaca::parseNumber("1,5", v));
  CHECK(!proto::Alpaca::parseNumber("0x10", v));
  CHECK(!proto::Alpaca::parseNumber("nan", v));
  CHECK(!proto::Alpaca::parseNumber(" 1", v));
  CHECK(!proto::Alpaca::parseNumber("BadValue", v));
  CHECK(proto::Alpaca::parseInteger("-12", l) && l == -12);
  CHECK(!proto::Alpaca::parseInteger("1.0", l));
  CHECK(!proto::Alpaca::parseInteger("", l));
}

// ---------------------------------------------------------------- captive DNS

namespace {
std::string dnsQuery(const char* name, uint16_t type, uint16_t id = 0x1234) {
  std::string q;
  q += static_cast<char>(id >> 8);
  q += static_cast<char>(id & 0xFF);
  q += std::string("\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00", 10);  // RD, 1 question
  std::string n = name;
  size_t start = 0;
  while (start <= n.size()) {
    size_t dot = n.find('.', start);
    if (dot == std::string::npos) dot = n.size();
    q += static_cast<char>(dot - start);
    q += n.substr(start, dot - start);
    start = dot + 1;
  }
  q += '\0';
  q += static_cast<char>(type >> 8);
  q += static_cast<char>(type & 0xFF);
  q += std::string("\x00\x01", 2);
  return q;
}
}  // namespace

TEST("net: captive DNS answers every A query with the telescope's address") {
  std::string q = dnsQuery("connectivitycheck.gstatic.com", 1), r;
  CHECK(captiveDnsReply(reinterpret_cast<const uint8_t*>(q.data()), q.size(), 0xC0A80401, r));
  CHECK(r.size() == q.size() + 16);
  CHECK(r[0] == 0x12 && r[1] == 0x34);
  CHECK((static_cast<uint8_t>(r[2]) & 0x80) != 0);   // response
  CHECK((static_cast<uint8_t>(r[2]) & 0x01) != 0);   // RD copied
  CHECK((static_cast<uint8_t>(r[3]) & 0x0F) == 0);   // NOERROR
  CHECK(r[7] == 1);                                   // one answer
  CHECK(r.substr(12, q.size() - 12) == q.substr(12)); // question echoed
  CHECK(r.substr(r.size() - 4) == std::string("\xC0\xA8\x04\x01", 4));
  // AAAA: empty NOERROR.
  q = dnsQuery("example.com", 28);
  CHECK(captiveDnsReply(reinterpret_cast<const uint8_t*>(q.data()), q.size(), 0xC0A80401, r));
  CHECK(r.size() == q.size() && r[7] == 0 && (r[3] & 0x0F) == 0);
  // Responses are ignored; truncated questions get FORMERR.
  std::string resp = q;
  resp[2] = static_cast<char>(resp[2] | 0x80);
  CHECK(!captiveDnsReply(reinterpret_cast<const uint8_t*>(resp.data()), resp.size(), 1, r));
  std::string trunc = q.substr(0, q.size() - 3);
  CHECK(captiveDnsReply(reinterpret_cast<const uint8_t*>(trunc.data()), trunc.size(), 1, r));
  CHECK((r[3] & 0x0F) == 1);
  CHECK(!captiveDnsReply(reinterpret_cast<const uint8_t*>("\x00\x01"), 2, 1, r));
}

// ---------------------------------------------------------------- the server over loopback sockets

namespace {

int freePort(int type = SOCK_STREAM) {
  int fd = ::socket(AF_INET, type, 0);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0;
  ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
  socklen_t l = sizeof(a);
  ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &l);
  ::close(fd);
  return ntohs(a.sin_port);
}

struct Client {
  int fd = -1;
  explicit Client(int port) {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(static_cast<uint16_t>(port));
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
      ::close(fd);
      fd = -1;
    }
  }
  ~Client() {
    if (fd >= 0) ::close(fd);
  }
  void send(const std::string& s) { ::send(fd, s.data(), s.size(), MSG_NOSIGNAL); }
  // Reads what is available; returns false once the server has closed the connection.
  bool read(std::string& into) {
    char b[8192];
    while (true) {
      ssize_t n = ::recv(fd, b, sizeof(b), MSG_DONTWAIT);
      if (n > 0) {
        into.append(b, static_cast<size_t>(n));
        continue;
      }
      if (n == 0) return false;  // closed
      return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
  }
};

struct Rig {
  sim::SimRunner r{21};
  sim::SimControl control{r.hal, r.world, r.app};
  ServerConfig cfg;
  std::unique_ptr<Server> srv;
  explicit Rig(int maxClients = 10) {
    cfg.httpPort = freePort();
    cfg.alpacaPort = freePort();
    cfg.lx200PortA = freePort();
    cfg.lx200PortB = freePort();
    cfg.discoveryPort = 0;
    cfg.dnsPort = 0;
    cfg.bindLoopbackOnly = true;
    cfg.maxClients = maxClients;
    cfg.rpcHook = [this](const std::string& m, const json::Value& a, app::RpcResult& out) {
      return control.rpc(m, a, out);
    };
    srv = std::make_unique<Server>(r.app, cfg);
    std::string err;
    CHECK_MSG(srv->start(err), err);
  }
  // Polls the server (and runs the simulated telescope 10 ms per round) until `done` or the round limit.
  bool pump(Client& c, std::string& got, const std::function<bool(const std::string&)>& done, int rounds = 200) {
    for (int i = 0; i < rounds; i++) {
      srv->poll(0);
      bool open = c.read(got);
      if (done(got)) return true;
      if (!open) return done(got);
      r.run(0.01);
    }
    return false;
  }
  void spin(int rounds) {
    for (int i = 0; i < rounds; i++) {
      srv->poll(0);
      r.run(0.01);
    }
  }
};

bool hasAll(const std::string& s, std::initializer_list<const char*> parts) {
  for (const char* p : parts)
    if (s.find(p) == std::string::npos) return false;
  return true;
}

// Splits concatenated server WebSocket frames (unmasked) into payloads.
std::vector<std::string> wsFrames(std::string& buf) {
  std::vector<std::string> out;
  ws::Decoder d(1 << 20, false);
  std::string p;
  while (true) {
    auto ev = d.next(buf, p);
    if (ev == ws::Decoder::Event::NeedMore || ev == ws::Decoder::Event::Error) break;
    if (ev == ws::Decoder::Event::Close) out.push_back("<close>");
    else if (ev == ws::Decoder::Event::Pong) out.push_back("<pong:" + p + ">");
    else out.push_back(p);
  }
  return out;
}

}  // namespace

TEST("net: server: static files with gzip, ETag, 304, HEAD, pipelining and 404") {
  Rig g;
  Client c(g.cfg.httpPort);
  std::string got;
  c.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\nGET /app.3f2a1c.js HTTP/1.1\r\nHost: x\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("console.log(1)") != std::string::npos; }));
  CHECK(hasAll(got, {"HTTP/1.1 200 OK", "Content-Encoding: gzip", "ETag: \"i1\"", "Cache-Control: no-cache",
                     "Content-Length: 9", "Cache-Control: public, max-age=31536000, immutable"}));
  CHECK(got.find("HTTP/1.1 200") != got.rfind("HTTP/1.1 200"));  // two responses
  got.clear();
  c.send("GET /index.html HTTP/1.1\r\nIf-None-Match: \"zz\", W/\"i1\"\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("\r\n\r\n") != std::string::npos; }));
  CHECK(hasAll(got, {"HTTP/1.1 304 Not Modified", "ETag: \"i1\""}));
  CHECK(got.find("Content-Length") == std::string::npos);
  got.clear();
  c.send("HEAD /cat/stars.json HTTP/1.1\r\n\r\nGET /nothing-here HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("Not found") != std::string::npos; }));
  CHECK(hasAll(got, {"Content-Length: 17", "application/json", "HTTP/1.1 404"}));
  CHECK(got.find("\"rows\"") == std::string::npos);  // HEAD: no body
  got.clear();
  c.send("BREW / HTTP/1.1\r\n\r\nGET /../etc/passwd HTTP/1.1\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("404") != std::string::npos; }));
  CHECK(got.find("405 Method Not Allowed") != std::string::npos);
  got.clear();
  c.send("GET / HTTP/1.1\r\nBroken header\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string&) { return false; }, 50) == false);
  CHECK(hasAll(got, {"400 Bad Request", "Connection: close"}));
}

TEST("net: server: captive portal probes and foreign hosts during first setup") {
  Rig g;
  Client c(g.cfg.httpPort);
  std::string got;
  c.send("GET /generate_204 HTTP/1.1\r\nHost: connectivitycheck.gstatic.com\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("</html>") != std::string::npos; }));
  std::string loc = "Location: http://127.0.0.1:" + std::to_string(g.cfg.httpPort) + "/\r\n";
  CHECK(hasAll(got, {"302 Found", loc.c_str()}));
  got.clear();
  c.send("GET /some/page HTTP/1.1\r\nHost: www.example.com\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("</html>") != std::string::npos; }));
  CHECK(got.find("302 Found") != std::string::npos);
  // Setup done: the normal "internet works" answers.
  CHECK(simtest::call(g.r, "settings.set", R"({"setupDone":true})").ok);
  got.clear();
  c.send("GET /generate_204 HTTP/1.1\r\nHost: x\r\n\r\nGET /hotspot-detect.html HTTP/1.1\r\n\r\n"
         "GET /ncsi.txt HTTP/1.1\r\n\r\nGET /some/page HTTP/1.1\r\nHost: www.example.com\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("Not found") != std::string::npos; }));
  CHECK(hasAll(got, {"204 No Content", "<BODY>Success</BODY>", "Microsoft NCSI", "404 Not Found"}));
}

TEST("net: server: API routes (settings backup and restore, log, telemetry, diag)") {
  Rig g;
  Client c(g.cfg.httpPort);
  std::string got;
  c.send("GET /api/settings.json HTTP/1.1\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("\"user\"") != std::string::npos; }));
  CHECK(hasAll(got, {"Content-Disposition: attachment; filename=\"telescope-settings.json\"", "\"rockerstep\":1"}));
  std::string backup = got.substr(got.find("\r\n\r\n") + 4);
  // Change something, then restore the backup over HTTP.
  CHECK(simtest::call(g.r, "settings.set", R"({"site":{"lat":12.5}})").ok);
  got.clear();
  c.send("POST /api/settings HTTP/1.1\r\nContent-Type: application/json\r\nContent-Length: " +
         std::to_string(backup.size()) + "\r\nExpect: 100-continue\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("100 Continue") != std::string::npos; }));
  c.send(backup);
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("{\"ok\":true}") != std::string::npos; }));
  CHECK_NEAR(g.r.app.settings().lat, 44.43, 1e-9);
  got.clear();
  c.send("POST /api/settings HTTP/1.1\r\nContent-Length: 7\r\n\r\nnot-js!");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("\"ok\":false") != std::string::npos; }));
  CHECK(got.find("400 Bad Request") != std::string::npos);
  got.clear();
  c.send("GET /api/log.txt HTTP/1.1\r\n\r\nGET /api/telemetry.csv HTTP/1.1\r\n\r\nGET /api/diag HTTP/1.1\r\n\r\n");
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("\"encoders\"") != std::string::npos; }));
  CHECK(hasAll(got, {"settings restored", "t_s,az_err_arcsec", "text/csv"}));
}

TEST("net: server: firmware upload is streamed to the HAL") {
  Rig g;
  Client c(g.cfg.httpPort);
  std::string img(200000, '\x5a');
  img[0] = static_cast<char>(0xE9);
  std::string got;
  c.send("POST /api/ota HTTP/1.1\r\nContent-Length: " + std::to_string(img.size()) + "\r\n\r\n");
  for (size_t off = 0; off < img.size(); off += 16384) {
    c.send(img.substr(off, 16384));
    g.spin(2);
  }
  CHECK(g.pump(c, got, [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; }));
  CHECK(g.r.hal.otaBytes() == img.size());
  g.r.run(2.0);
  CHECK(g.r.hal.rebootRequested());
  // A bad image is refused with a message, and the connection stays usable.
  Rig g2;
  Client c2(g2.cfg.httpPort);
  got.clear();
  std::string bad(4096, 'x');
  c2.send("POST /api/ota HTTP/1.1\r\nContent-Length: 4096\r\n\r\n" + bad + "GET /index.html HTTP/1.1\r\n\r\n");
  CHECK(g2.pump(c2, got, [](const std::string& s) { return s.find("ETag") != std::string::npos; }));
  CHECK(hasAll(got, {"\"ok\":false", "not an ESP32 firmware image", "200 OK"}));
  got.clear();
  Client c3(g2.cfg.httpPort);
  c3.send("POST /api/ota HTTP/1.1\r\n\r\n");
  CHECK(g2.pump(c3, got, [](const std::string& s) { return s.find("Content-Length (the") != std::string::npos; }));
  CHECK(got.find("411 Length Required") != std::string::npos);
}

TEST("net: server: WebSocket hello, state stream, RPC, ping, deadman on close") {
  Rig g;
  simtest::setup(g.r);
  auto c = std::make_unique<Client>(g.cfg.httpPort);
  std::string got;
  c->send("GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
          "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
  CHECK(g.pump(*c, got, [](const std::string& s) { return s.find("\"t\":\"state\"") != std::string::npos; }));
  CHECK(hasAll(got, {"101 Switching Protocols", "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo="}));
  std::string frames = got.substr(got.find("\r\n\r\n") + 4);
  auto f = wsFrames(frames);
  CHECK(f.size() >= 2 && f[0] == "{\"t\":\"hello\",\"fw\":\"0.1.0\",\"sim\":true}");
  // About ten state messages per second.
  std::string more;
  g.pump(*c, more, [](const std::string&) { return false; }, 100);  // 1 s
  auto states = wsFrames(more);
  CHECK_MSG(states.size() >= 8 && states.size() <= 12, "states in 1 s: " + std::to_string(states.size()));
  // RPC: request ids are echoed (numbers or strings); errors come back with a code and text.
  const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
  std::string out;
  ws::appendMaskedFrame(out, ws::kText, R"({"id":7,"m":"settings.get"})", mask);
  ws::appendMaskedFrame(out, ws::kText, R"({"id":"x","m":"no.such"})", mask);
  ws::appendMaskedFrame(out, ws::kText, R"(not json)", mask);
  ws::appendMaskedFrame(out, ws::kPing, "hi", mask);
  ws::appendMaskedFrame(out, ws::kText, R"({"id":8,"m":"sim.state"})", mask);
  c->send(out);
  got.clear();
  CHECK(g.pump(*c, got, [](const std::string& s) { return s.find("\"id\":8") != std::string::npos; }));
  CHECK(hasAll(got, {"{\"t\":\"res\",\"id\":7,\"ok\":true,\"r\":{\"site\"",
                     "\"id\":\"x\",\"ok\":false,\"code\":\"UNKNOWN_METHOD\"",
                     "\"id\":null,\"ok\":false,\"code\":\"BAD_PARAM\"", "\"hand\":\"idle\""}));
  auto rf = wsFrames(got);
  bool pong = false;
  for (auto& s : rf)
    if (s == "<pong:hi>") pong = true;
  CHECK(pong);
  // Jog at the slowest speed, then drop the connection: the jog stops at once (not after the deadman).
  out.clear();
  ws::appendMaskedFrame(out, ws::kText, R"({"id":9,"m":"mount.speed","a":{"index":0}})", mask);
  ws::appendMaskedFrame(out, ws::kText, R"({"id":10,"m":"mount.jog","a":{"az":1,"alt":0}})", mask);
  c->send(out);
  got.clear();
  CHECK(g.pump(*c, got, [](const std::string& s) { return s.find("\"id\":10,\"ok\":true") != std::string::npos; }));
  g.r.run(0.1);
  CHECK(simtest::call(g.r, "align.status").ok);
  CHECK_EQ_STR(json::Value::parse(g.r.app.stateJson())["mount"]["state"].asStr(), "jogging");
  c.reset();
  g.spin(2);
  g.r.run(0.15);
  CHECK_EQ_STR(json::Value::parse(g.r.app.stateJson())["mount"]["state"].asStr(), "idle");
  // Close handshake.
  Client c2(g.cfg.httpPort);
  got.clear();
  c2.send("GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
          "Sec-WebSocket-Key: AQIDBAUGBwgJCgsMDQ4PEA==\r\n\r\n");
  CHECK(g.pump(c2, got, [](const std::string& s) { return s.find("\"t\":\"state\"") != std::string::npos; }));
  out.clear();
  ws::appendMaskedFrame(out, ws::kClose, std::string("\x03\xe8", 2), mask);
  c2.send(out);
  got.clear();
  CHECK(!g.pump(c2, got, [](const std::string&) { return false; }, 50));  // the server closes
  std::string tail = got;
  bool closed = false;
  for (auto& s : wsFrames(tail))
    if (s == "<close>") closed = true;
  CHECK(closed);
  // Bad upgrades.
  Client c3(g.cfg.httpPort);
  got.clear();
  c3.send("GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 8\r\n"
          "Sec-WebSocket-Key: AQIDBAUGBwgJCgsMDQ4PEA==\r\n\r\n");
  g.pump(c3, got, [](const std::string&) { return false; }, 20);
  CHECK(hasAll(got, {"426", "Sec-WebSocket-Version: 13"}));
}

TEST("net: server: LX200 and Basic Encoder on the same port, Alpaca on its own port") {
  Rig g;
  Client lx(g.cfg.lx200PortA), be(g.cfg.lx200PortB), ap(g.cfg.alpacaPort);
  std::string a, b, c;
  lx.send("#:GVP#");
  be.send("V");
  ap.send("GET /api/v1/telescope/0/interfaceversion?ClientTransactionID=9 HTTP/1.1\r\nHost: t\r\n\r\n");
  CHECK(g.pump(lx, a, [](const std::string& s) { return s == "Rockerstep#"; }));
  CHECK(g.pump(be, b, [](const std::string& s) { return s == "Rockerstep\r"; }));
  CHECK(g.pump(ap, c, [](const std::string& s) { return s.find("\"ErrorMessage\"") != std::string::npos; }));
  CHECK(hasAll(c, {"\"Value\":3", "\"ClientTransactionID\":9"}));
  // An LX200 move from a client that then disappears is stopped.
  lx.send(":RG#:Mn#");
  g.spin(5);
  CHECK_EQ_STR(json::Value::parse(g.r.app.stateJson())["mount"]["state"].asStr(), "jogging");
  ::close(lx.fd);
  lx.fd = -1;
  g.spin(3);
  g.r.run(0.2);
  CHECK_EQ_STR(json::Value::parse(g.r.app.stateJson())["mount"]["state"].asStr(), "idle");
}

TEST("net: server: maxClients closes idle keep-alive connections first, then refuses") {
  Rig g(3);
  Client a(g.cfg.httpPort), b(g.cfg.lx200PortA);
  std::string ga, gb;
  a.send("GET /index.html HTTP/1.1\r\n\r\n");
  CHECK(g.pump(a, ga, [](const std::string& s) { return s.find("ETag") != std::string::npos; }));
  // Crowded (one slot left): replies say Connection: close.
  CHECK(ga.find("Connection: close") != std::string::npos);
  b.send(":GVP#");
  CHECK(g.pump(b, gb, [](const std::string& s) { return s == "Rockerstep#"; }));
  // `a` was closed after its reply. Now: b, an idle keep-alive HTTP client and another LX200 client.
  Client k(g.cfg.httpPort);
  g.spin(2);
  Client l1(g.cfg.lx200PortA);
  g.spin(2);
  CHECK(g.srv->clientCount() == 3);
  // A fourth client: the idle HTTP connection makes room for it.
  Client l2(g.cfg.lx200PortA);
  g.spin(3);
  std::string g2, gk;
  l2.send(":GVP#");
  CHECK(g.pump(l2, g2, [](const std::string& s) { return s == "Rockerstep#"; }));
  CHECK(!k.read(gk));  // closed by the server
  // A fifth: nothing idle to drop, refused.
  Client l3(g.cfg.lx200PortA);
  g.spin(3);
  std::string g3;
  l3.send(":GVP#");
  CHECK(!g.pump(l3, g3, [](const std::string& s) { return s == "Rockerstep#"; }, 20));
  CHECK(g3.empty());
  CHECK(g.srv->clientCount() == 3);
  std::string gb2;
  b.send(":GVN#");
  CHECK(g.pump(b, gb2, [](const std::string& s) { return s == "0.1.0#"; }));  // the others still work
}

TEST("net: server: a client that never reads does not block the others") {
  Rig g;
  simtest::setup(g.r);
  const char* up =
      "GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
      "Sec-WebSocket-Key: AQIDBAUGBwgJCgsMDQ4PEA==\r\n\r\n";
  Client slow(g.cfg.httpPort), fast(g.cfg.httpPort);
  int small = 4096;
  ::setsockopt(slow.fd, SOL_SOCKET, SO_RCVBUF, &small, sizeof(small));
  slow.send(up);
  fast.send(up);
  std::string got;
  int states = 0;
  for (int i = 0; i < 600; i++) {  // 6 simulated seconds; `slow` never reads
    g.srv->poll(0);
    fast.read(got);
    g.r.run(0.01);
  }
  for (auto& s : wsFrames(got = got.substr(got.find("\r\n\r\n") + 4)))
    if (s.find("\"t\":\"state\"") != std::string::npos) states++;
  CHECK_MSG(states > 50, "states received by the reading client: " + std::to_string(states));
  CHECK(g.srv->clientCount() == 2);
}
