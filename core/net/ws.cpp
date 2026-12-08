#include "ws.h"

namespace dob::net::ws {

namespace {
void appendHeader(std::string& out, uint8_t opcode, size_t len, bool fin, bool masked) {
  out += static_cast<char>((fin ? 0x80 : 0x00) | (opcode & 0x0F));
  uint8_t m = masked ? 0x80 : 0x00;
  if (len < 126) {
    out += static_cast<char>(m | len);
  } else if (len <= 0xFFFF) {
    out += static_cast<char>(m | 126);
    out += static_cast<char>((len >> 8) & 0xFF);
    out += static_cast<char>(len & 0xFF);
  } else {
    out += static_cast<char>(m | 127);
    uint64_t l = len;
    for (int i = 7; i >= 0; i--) out += static_cast<char>((l >> (8 * i)) & 0xFF);
  }
}
}  // namespace

void appendFrame(std::string& out, uint8_t opcode, std::string_view payload, bool fin) {
  appendHeader(out, opcode, payload.size(), fin, false);
  out.append(payload.data(), payload.size());
}

void appendMaskedFrame(std::string& out, uint8_t opcode, std::string_view payload, const uint8_t mask[4], bool fin) {
  appendHeader(out, opcode, payload.size(), fin, true);
  for (int i = 0; i < 4; i++) out += static_cast<char>(mask[i]);
  for (size_t i = 0; i < payload.size(); i++) out += static_cast<char>(payload[i] ^ static_cast<char>(mask[i & 3]));
}

void appendClose(std::string& out, uint16_t code, std::string_view reason) {
  std::string p;
  p += static_cast<char>(code >> 8);
  p += static_cast<char>(code & 0xFF);
  p.append(reason.substr(0, 123));
  appendFrame(out, kClose, p);
}

bool validUtf8(std::string_view s) {
  size_t i = 0;
  while (i < s.size()) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      i++;
      continue;
    }
    int n;
    uint32_t cp;
    if ((c & 0xE0) == 0xC0) {
      n = 1;
      cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
      n = 2;
      cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
      n = 3;
      cp = c & 0x07;
    } else {
      return false;
    }
    if (i + n >= s.size()) return false;  // truncated sequence
    for (int k = 1; k <= n; k++) {
      unsigned char d = static_cast<unsigned char>(s[i + k]);
      if ((d & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (d & 0x3F);
    }
    // Overlong forms, surrogates and values above U+10FFFF are invalid.
    if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000)) return false;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += n + 1;
  }
  return true;
}

Decoder::Decoder(size_t maxMessage, bool requireMask) : max_(maxMessage), requireMask_(requireMask) {}

Decoder::Event Decoder::error(uint16_t code, const char* text) {
  err_ = code;
  errText_ = text;
  return Event::Error;
}

Decoder::Event Decoder::next(std::string& buf, std::string& payload) {
  while (true) {
    if (err_) return Event::Error;
    if (buf.size() < 2) return Event::NeedMore;
    const uint8_t b0 = static_cast<uint8_t>(buf[0]), b1 = static_cast<uint8_t>(buf[1]);
    const bool fin = b0 & 0x80;
    const uint8_t opcode = b0 & 0x0F;
    if (b0 & 0x70) return error(1002, "reserved bits set");
    const bool masked = b1 & 0x80;
    uint64_t len = b1 & 0x7F;
    size_t hdr = 2;
    if (len == 126) {
      if (buf.size() < 4) return Event::NeedMore;
      len = (uint64_t(uint8_t(buf[2])) << 8) | uint8_t(buf[3]);
      hdr = 4;
    } else if (len == 127) {
      if (buf.size() < 10) return Event::NeedMore;
      len = 0;
      for (int i = 0; i < 8; i++) len = (len << 8) | uint8_t(buf[2 + i]);
      if (len >> 63) return error(1002, "bad frame length");
      hdr = 10;
    }
    if (requireMask_ && !masked) return error(1002, "client frames must be masked");
    const bool control = opcode >= 0x8;
    if (control && (!fin || len > 125)) return error(1002, "bad control frame");
    if (!(opcode <= kBinary || opcode == kClose || opcode == kPing || opcode == kPong))
      return error(1002, "unknown opcode");
    if (!control) {
      // Reject oversize messages from the header, before buffering the payload.
      uint64_t total = len + (opcode == kContinuation ? msg_.size() : 0);
      if (total > max_) return error(1009, "message too big");
    }
    size_t maskAt = hdr;
    if (masked) hdr += 4;
    if (buf.size() < hdr + len) return Event::NeedMore;

    payload.assign(buf, hdr, static_cast<size_t>(len));
    if (masked) {
      const char* m = buf.data() + maskAt;
      for (size_t i = 0; i < payload.size(); i++) payload[i] = static_cast<char>(payload[i] ^ m[i & 3]);
    }
    buf.erase(0, hdr + static_cast<size_t>(len));

    switch (opcode) {
      case kContinuation:
        if (!inMessage_) return error(1002, "unexpected continuation frame");
        msg_ += payload;
        if (!fin) continue;
        inMessage_ = false;
        payload.swap(msg_);
        msg_.clear();
        if (msgOpcode_ == kText) {
          if (!validUtf8(payload)) return error(1007, "invalid UTF-8 text");
          return Event::Text;
        }
        return Event::Binary;
      case kText:
      case kBinary:
        if (inMessage_) return error(1002, "expected a continuation frame");
        if (!fin) {
          inMessage_ = true;
          msgOpcode_ = opcode;
          msg_.swap(payload);
          payload.clear();
          continue;
        }
        if (opcode == kText) {
          if (!validUtf8(payload)) return error(1007, "invalid UTF-8 text");
          return Event::Text;
        }
        return Event::Binary;
      case kClose:
        if (payload.size() == 1) return error(1002, "bad close frame");
        if (payload.size() >= 2) {
          closeCode_ = static_cast<uint16_t>((uint8_t(payload[0]) << 8) | uint8_t(payload[1]));
          payload.erase(0, 2);
        } else {
          closeCode_ = 1005;
        }
        return Event::Close;
      case kPing:
        return Event::Ping;
      case kPong:
        return Event::Pong;
      default:
        return error(1002, "unknown opcode");
    }
  }
}

}  // namespace dob::net::ws
