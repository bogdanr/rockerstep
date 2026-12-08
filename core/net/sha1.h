// SHA-1 (RFC 3174) and base64 (RFC 4648), just enough for the WebSocket handshake (RFC 6455).
// Implemented here so the core needs no crypto library (no mbedtls on the host build).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace dob::net {

class Sha1 {
 public:
  Sha1();
  void update(const void* data, size_t len);
  void final(uint8_t digest[20]);

 private:
  void block(const uint8_t* p);
  uint32_t h_[5];
  uint64_t bytes_ = 0;
  uint8_t buf_[64];
  size_t used_ = 0;
};

void sha1(const void* data, size_t len, uint8_t digest[20]);

std::string base64Encode(const uint8_t* data, size_t len);
// Strict decoder: padding required, no whitespace. Returns false on malformed input.
bool base64Decode(std::string_view in, std::string& out);

// Sec-WebSocket-Accept value for a client's Sec-WebSocket-Key.
std::string wsAcceptKey(std::string_view clientKey);

}  // namespace dob::net
