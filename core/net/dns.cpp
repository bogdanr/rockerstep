#include "dns.h"

namespace dob::net {

namespace {
void put16(std::string& o, uint16_t v) {
  o += static_cast<char>(v >> 8);
  o += static_cast<char>(v & 0xFF);
}
void put32(std::string& o, uint32_t v) {
  put16(o, static_cast<uint16_t>(v >> 16));
  put16(o, static_cast<uint16_t>(v & 0xFFFF));
}
}  // namespace

bool captiveDnsReply(const uint8_t* q, size_t n, uint32_t ipv4, std::string& r) {
  r.clear();
  if (n < 12) return false;
  const uint16_t flags = static_cast<uint16_t>((q[2] << 8) | q[3]);
  if (flags & 0x8000) return false;  // a response, not a query
  const uint16_t opcode = (flags >> 11) & 0xF;
  const uint16_t qdcount = static_cast<uint16_t>((q[4] << 8) | q[5]);
  const uint16_t rd = flags & 0x0100;

  auto header = [&](uint16_t rcode, uint16_t qd, uint16_t an) {
    r.append(reinterpret_cast<const char*>(q), 2);  // same ID
    put16(r, static_cast<uint16_t>(0x8000 | (opcode << 11) | 0x0400 | rd | rcode));  // QR, AA
    put16(r, qd);
    put16(r, an);
    put16(r, 0);
    put16(r, 0);
  };
  if (opcode != 0) {
    header(4, 0, 0);  // NOTIMP
    return true;
  }
  if (qdcount == 0) {
    header(1, 0, 0);  // FORMERR
    return true;
  }
  // First question: QNAME (labels, no compression in queries), QTYPE, QCLASS.
  size_t i = 12, nameLen = 0;
  while (true) {
    if (i >= n) {
      r.clear();
      header(1, 0, 0);
      return true;
    }
    uint8_t l = q[i];
    if (l == 0) {
      i++;
      break;
    }
    if (l > 63 || i + 1 + l > n || (nameLen += l + 1) > 255) {
      header(1, 0, 0);
      return true;
    }
    i += 1 + l;
  }
  if (i + 4 > n) {
    header(1, 0, 0);
    return true;
  }
  const uint16_t qtype = static_cast<uint16_t>((q[i] << 8) | q[i + 1]);
  const uint16_t qclass = static_cast<uint16_t>((q[i + 2] << 8) | q[i + 3]);
  const size_t qEnd = i + 4;
  const bool answerA = (qtype == 1 || qtype == 255) && (qclass == 1 || qclass == 255);
  header(0, 1, answerA ? 1 : 0);
  r.append(reinterpret_cast<const char*>(q + 12), qEnd - 12);
  if (answerA) {
    put16(r, 0xC00C);  // name: pointer to the question
    put16(r, 1);       // A
    put16(r, 1);       // IN
    put32(r, 60);      // TTL (s): short, the phone moves on once it has internet again
    put16(r, 4);
    put32(r, ipv4);
  }
  return true;
}

}  // namespace dob::net
