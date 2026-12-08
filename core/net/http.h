// HTTP/1.1 request reader (incremental, pipelining, bounded memory), URL/form decoding and small helpers.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dob::net {

struct HttpRequest {
  std::string method;          // as sent, e.g. "GET"
  std::string target;          // raw request target, e.g. "/api/v1/telescope/0/tracking?ClientID=1"
  std::string path;            // percent-decoded path without the query
  std::string query;           // raw query string (after '?'), not decoded
  int versionMinor = 1;        // HTTP/1.<versionMinor>
  std::vector<std::pair<std::string, std::string>> headers;  // names lower-cased, values trimmed
  size_t contentLength = 0;
  std::string body;            // whole body (unless streamed)

  // Header value by lower-case name, or nullptr.
  const std::string* header(std::string_view lowerName) const;
  // Persistent connection wanted by the client (HTTP/1.1 default, HTTP/1.0 with "Connection: keep-alive").
  bool wantsKeepAlive() const;
  // True if a comma-separated header contains `token` (case-insensitive), e.g. Connection: Upgrade.
  bool headerHasToken(std::string_view lowerName, std::string_view token) const;
  void clear();
};

// Incremental request reader. Bytes are appended as they arrive; complete requests come out in order.
// Bodies are collected up to maxBody, or streamed to the caller when the stream predicate says so
// (firmware upload).
class RequestReader {
 public:
  enum class Event {
    NeedMore,     // wait for more bytes
    Request,      // `req` holds a complete request with its body
    StreamStart,  // `req` holds the head of a streamed request; take the body with takeStream()
    Error,        // malformed or too large: reply errorStatus() and close the connection
  };
  using StreamPredicate = bool (*)(const HttpRequest&);

  RequestReader(size_t maxHead = 8192, size_t maxBody = 65536);
  void setStreamPredicate(StreamPredicate p) { stream_ = p; }

  void append(const char* data, size_t n) { buf_.append(data, n); }
  size_t buffered() const { return buf_.size(); }
  // Raw bytes after the last request (e.g. the first WebSocket frames after an upgrade request).
  std::string takeRemaining();

  Event next(HttpRequest& req);

  // Streaming: body bytes still expected, and taking what has arrived (at most `max` bytes).
  size_t streamRemaining() const { return streamLeft_; }
  bool streaming() const { return state_ == State::Stream; }
  size_t takeStream(std::string& out, size_t max);

  // True while part of a request has been received (used for timeouts and idle detection).
  bool midRequest() const { return state_ != State::Head || !buf_.empty(); }
  // True once after the head of a request with "Expect: 100-continue" whose body is still to come:
  // the caller should send "HTTP/1.1 100 Continue".
  bool takeExpectContinue() {
    bool r = expectContinue_;
    expectContinue_ = false;
    return r;
  }
  int errorStatus() const { return errStatus_; }
  const std::string& errorText() const { return errText_; }

 private:
  enum class State { Head, Body, Stream, Failed };
  Event fail(int status, const char* text);
  int parseHead(std::string_view head, HttpRequest& req);

  size_t maxHead_, maxBody_;
  StreamPredicate stream_ = nullptr;
  std::string buf_;
  size_t scanned_ = 0;  // bytes already searched for the end of the head
  State state_ = State::Head;
  size_t bodyLeft_ = 0, streamLeft_ = 0;
  HttpRequest pending_;
  bool expectContinue_ = false;
  int errStatus_ = 0;
  std::string errText_;
};

// Decodes %XX escapes (and '+' as space when `plusIsSpace`). Returns false on a bad escape.
bool percentDecode(std::string_view in, std::string& out, bool plusIsSpace);
// Parses "a=1&b=two" (query strings and application/x-www-form-urlencoded bodies).
// Pairs with bad escapes are skipped. Empty names are skipped.
void parseUrlEncoded(std::string_view in, std::vector<std::pair<std::string, std::string>>& out);

bool iequals(std::string_view a, std::string_view b);
std::string toLower(std::string_view s);
const char* httpReason(int status);

}  // namespace dob::net
