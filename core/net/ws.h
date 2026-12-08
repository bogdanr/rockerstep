// WebSocket framing (RFC 6455): server-side encoder and an incremental decoder for client frames.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace dob::net::ws {

enum Opcode : uint8_t { kContinuation = 0x0, kText = 0x1, kBinary = 0x2, kClose = 0x8, kPing = 0x9, kPong = 0xA };

// Appends one unmasked frame (server -> client).
void appendFrame(std::string& out, uint8_t opcode, std::string_view payload, bool fin = true);
// Appends one masked frame (client -> server); used by tests.
void appendMaskedFrame(std::string& out, uint8_t opcode, std::string_view payload, const uint8_t mask[4],
                       bool fin = true);
// Appends a Close frame with a status code and an optional reason.
void appendClose(std::string& out, uint16_t code, std::string_view reason = {});

bool validUtf8(std::string_view s);

class Decoder {
 public:
  enum class Event { NeedMore, Text, Binary, Ping, Pong, Close, Error };

  explicit Decoder(size_t maxMessage = 65536, bool requireMask = true);
  // Consumes complete frames from the front of `buf` and returns the next event. Fragmented messages
  // are reassembled (control frames may arrive in between). `payload` gets the message, the ping/pong
  // data or the close reason.
  Event next(std::string& buf, std::string& payload);

  uint16_t errorCode() const { return err_; }       // close code to send after Error
  const char* errorText() const { return errText_; }
  uint16_t closeCode() const { return closeCode_; }  // status code in the peer's Close frame (1005 = none)

 private:
  Event error(uint16_t code, const char* text);
  size_t max_;
  bool requireMask_;
  std::string msg_;
  uint8_t msgOpcode_ = 0;
  bool inMessage_ = false;
  uint16_t err_ = 0;
  const char* errText_ = "";
  uint16_t closeCode_ = 1005;
};

}  // namespace dob::net::ws
