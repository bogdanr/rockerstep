#include "http.h"

#include <cstring>

namespace dob::net {

namespace {
bool isTokenChar(char c) {
  if (c >= 'a' && c <= 'z') return true;
  if (c >= 'A' && c <= 'Z') return true;
  if (c >= '0' && c <= '9') return true;
  return std::strchr("!#$%&'*+-.^_`|~", c) != nullptr && c != 0;
}
char lowerChar(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
std::string_view trimOws(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}
}  // namespace

// ---------------------------------------------------------------- helpers

bool iequals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++)
    if (lowerChar(a[i]) != lowerChar(b[i])) return false;
  return true;
}

std::string toLower(std::string_view s) {
  std::string r(s);
  for (char& c : r) c = lowerChar(c);
  return r;
}

bool percentDecode(std::string_view in, std::string& out, bool plusIsSpace) {
  out.clear();
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); i++) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= in.size()) return false;
      int h = hexValue(in[i + 1]), l = hexValue(in[i + 2]);
      if (h < 0 || l < 0) return false;
      out += static_cast<char>(h * 16 + l);
      i += 2;
    } else if (c == '+' && plusIsSpace) {
      out += ' ';
    } else {
      out += c;
    }
  }
  return true;
}

void parseUrlEncoded(std::string_view in, std::vector<std::pair<std::string, std::string>>& out) {
  while (!in.empty()) {
    size_t amp = in.find('&');
    std::string_view part = in.substr(0, amp);
    in = amp == std::string_view::npos ? std::string_view() : in.substr(amp + 1);
    if (part.empty()) continue;
    size_t eq = part.find('=');
    std::string_view k = part.substr(0, eq);
    std::string_view v = eq == std::string_view::npos ? std::string_view() : part.substr(eq + 1);
    std::string kd, vd;
    if (!percentDecode(k, kd, true) || !percentDecode(v, vd, true)) continue;
    if (kd.empty()) continue;
    out.emplace_back(std::move(kd), std::move(vd));
  }
}

const char* httpReason(int s) {
  switch (s) {
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 204: return "No Content";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 426: return "Upgrade Required";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    default: return "Unknown";
  }
}

// ---------------------------------------------------------------- HttpRequest

const std::string* HttpRequest::header(std::string_view lowerName) const {
  for (const auto& h : headers)
    if (h.first == lowerName) return &h.second;
  return nullptr;
}

bool HttpRequest::headerHasToken(std::string_view lowerName, std::string_view token) const {
  for (const auto& h : headers) {
    if (h.first != lowerName) continue;
    std::string_view v = h.second;
    while (!v.empty()) {
      size_t comma = v.find(',');
      std::string_view t = trimOws(v.substr(0, comma));
      if (iequals(t, token)) return true;
      if (comma == std::string_view::npos) break;
      v.remove_prefix(comma + 1);
    }
  }
  return false;
}

bool HttpRequest::wantsKeepAlive() const {
  if (headerHasToken("connection", "close")) return false;
  if (versionMinor >= 1) return true;
  return headerHasToken("connection", "keep-alive");
}

void HttpRequest::clear() {
  method.clear();
  target.clear();
  path.clear();
  query.clear();
  versionMinor = 1;
  headers.clear();
  contentLength = 0;
  body.clear();
}

// ---------------------------------------------------------------- RequestReader

RequestReader::RequestReader(size_t maxHead, size_t maxBody) : maxHead_(maxHead), maxBody_(maxBody) {}

std::string RequestReader::takeRemaining() {
  std::string r;
  r.swap(buf_);
  scanned_ = 0;
  return r;
}

RequestReader::Event RequestReader::fail(int status, const char* text) {
  state_ = State::Failed;
  errStatus_ = status;
  errText_ = text;
  buf_.clear();
  buf_.shrink_to_fit();
  return Event::Error;
}

int RequestReader::parseHead(std::string_view head, HttpRequest& req) {
  // Request line.
  size_t eol = head.find('\n');
  std::string_view line = head.substr(0, eol);
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
  size_t sp1 = line.find(' ');
  if (sp1 == std::string_view::npos || sp1 == 0) return 400;
  size_t sp2 = line.find(' ', sp1 + 1);
  if (sp2 == std::string_view::npos || sp2 == sp1 + 1) return 400;
  std::string_view method = line.substr(0, sp1);
  std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
  std::string_view version = line.substr(sp2 + 1);
  if (method.size() > 16) return 400;
  for (char c : method)
    if (!isTokenChar(c)) return 400;
  for (char c : target)
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F) return 400;
  if (version.size() != 8 || version.substr(0, 5) != "HTTP/" || version[6] != '.') return 400;
  if (version[5] != '1' || (version[7] != '0' && version[7] != '1')) {
    if (version[5] >= '0' && version[5] <= '9' && version[7] >= '0' && version[7] <= '9') return 505;
    return 400;
  }
  req.method = std::string(method);
  req.target = std::string(target);
  req.versionMinor = version[7] - '0';

  // Request target: origin-form, absolute-form (proxies) or "*".
  std::string_view t = target;
  if (t.substr(0, 7) == "http://" || t.substr(0, 8) == "https://") {
    size_t s = t.find("//") + 2;
    size_t p = t.find('/', s);
    t = p == std::string_view::npos ? std::string_view("/") : t.substr(p);
  }
  size_t hash = t.find('#');
  if (hash != std::string_view::npos) t = t.substr(0, hash);
  if (t == "*") {
    req.path = "*";
  } else {
    if (t.empty() || t[0] != '/') return 400;
    size_t q = t.find('?');
    std::string_view rawPath = t.substr(0, q);
    if (q != std::string_view::npos) req.query = std::string(t.substr(q + 1));
    if (!percentDecode(rawPath, req.path, false)) return 400;
    if (req.path.find('\0') != std::string::npos) return 400;
  }

  // Header fields.
  bool haveLength = false;
  while (eol != std::string_view::npos) {
    head.remove_prefix(eol + 1);
    eol = head.find('\n');
    line = head.substr(0, eol);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty()) break;
    if (line[0] == ' ' || line[0] == '\t') return 400;  // obsolete line folding
    size_t colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) return 400;
    std::string_view name = line.substr(0, colon);
    for (char c : name)
      if (!isTokenChar(c)) return 400;
    std::string_view value = trimOws(line.substr(colon + 1));
    std::string lname = toLower(name);
    if (lname == "content-length") {
      if (value.empty() || value.size() > 10) return value.size() > 10 ? 413 : 400;
      size_t n = 0;
      for (char c : value) {
        if (c < '0' || c > '9') return 400;
        n = n * 10 + static_cast<size_t>(c - '0');
      }
      if (haveLength && n != req.contentLength) return 400;
      haveLength = true;
      req.contentLength = n;
    } else if (lname == "transfer-encoding") {
      return 501;  // chunked request bodies are not supported (clients send Content-Length)
    }
    req.headers.emplace_back(std::move(lname), std::string(value));
  }
  return 0;
}

RequestReader::Event RequestReader::next(HttpRequest& req) {
  while (true) {
    switch (state_) {
      case State::Failed:
        return Event::Error;

      case State::Stream:
        if (streamLeft_ > 0) return Event::NeedMore;
        state_ = State::Head;
        continue;

      case State::Body: {
        if (buf_.size() < bodyLeft_) return Event::NeedMore;
        expectContinue_ = false;
        req = std::move(pending_);
        pending_.clear();
        req.body.assign(buf_, 0, bodyLeft_);
        buf_.erase(0, bodyLeft_);
        bodyLeft_ = 0;
        state_ = State::Head;
        return Event::Request;
      }

      case State::Head: {
        // Ignore empty lines between requests (RFC 9112 section 2.2).
        size_t skip = 0;
        while (skip < buf_.size() && (buf_[skip] == '\r' || buf_[skip] == '\n')) skip++;
        if (skip) {
          buf_.erase(0, skip);
          scanned_ = 0;
        }
        if (buf_.empty()) return Event::NeedMore;
        size_t from = scanned_ > 3 ? scanned_ - 3 : 0;
        size_t end = std::string::npos, endLen = 0;
        for (size_t i = from; i < buf_.size(); i++) {
          if (buf_[i] != '\n') continue;
          if (i + 1 < buf_.size() && buf_[i + 1] == '\n') {
            end = i;
            endLen = 2;
            break;
          }
          if (i + 2 < buf_.size() && buf_[i + 1] == '\r' && buf_[i + 2] == '\n') {
            end = i;
            endLen = 3;
            break;
          }
        }
        if (end == std::string::npos) {
          scanned_ = buf_.size();
          if (buf_.size() > maxHead_) return fail(431, "request header too large");
          return Event::NeedMore;
        }
        size_t headLen = end + endLen;
        if (headLen > maxHead_) return fail(431, "request header too large");
        req.clear();
        int st = parseHead(std::string_view(buf_.data(), end + 1), req);
        buf_.erase(0, headLen);
        scanned_ = 0;
        if (st != 0) {
          return fail(st, st == 501   ? "chunked request bodies are not supported"
                          : st == 505 ? "HTTP version not supported"
                          : st == 413 ? "request body too large"
                                      : "malformed request");
        }
        if (stream_ && stream_(req)) {
          streamLeft_ = req.contentLength;
          state_ = streamLeft_ > 0 ? State::Stream : State::Head;
          return Event::StreamStart;
        }
        if (req.contentLength > maxBody_) return fail(413, "request body too large");
        if (req.contentLength == 0) return Event::Request;
        pending_ = std::move(req);
        req.clear();
        bodyLeft_ = pending_.contentLength;
        state_ = State::Body;
        expectContinue_ = buf_.size() < bodyLeft_ && pending_.headerHasToken("expect", "100-continue");
        continue;
      }
    }
  }
}

size_t RequestReader::takeStream(std::string& out, size_t max) {
  out.clear();
  if (state_ != State::Stream) return 0;
  size_t n = buf_.size();
  if (n > streamLeft_) n = streamLeft_;
  if (n > max) n = max;
  out.assign(buf_, 0, n);
  buf_.erase(0, n);
  streamLeft_ -= n;
  if (streamLeft_ == 0) state_ = State::Head;
  return n;
}

}  // namespace dob::net
