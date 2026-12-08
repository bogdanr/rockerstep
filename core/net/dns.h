// Captive-portal DNS: every A query is answered with the telescope's own address, so a phone on the
// hotspot reaches the web interface whatever name it looks up. Other query types get an empty answer.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace dob::net {

// Builds the reply for one DNS query packet. `ipv4` is in host byte order (e.g. 0xC0A80401 = 192.168.4.1).
// Returns false if the packet must be ignored (a response, or too short to answer).
bool captiveDnsReply(const uint8_t* query, size_t len, uint32_t ipv4, std::string& reply);

}  // namespace dob::net
