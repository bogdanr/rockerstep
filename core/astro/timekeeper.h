// UTC clock = monotonic clock + offset. Set from the phone, LX200 clients or NTP.
#pragma once
#include <atomic>
#include <cstdint>

namespace dob::astro {

enum class TimeSource : uint8_t { None = 0, Phone, Lx200, Alpaca, Ntp, Manual };

inline const char* timeSourceName(TimeSource s) {
  switch (s) {
    case TimeSource::Phone: return "phone";
    case TimeSource::Lx200: return "lx200";
    case TimeSource::Alpaca: return "alpaca";
    case TimeSource::Ntp: return "ntp";
    case TimeSource::Manual: return "manual";
    default: return "none";
  }
}

class TimeKeeper {
 public:
  void set(int64_t utcUs, int64_t monoUs, TimeSource src) {
    offset_.store(utcUs - monoUs, std::memory_order_relaxed);
    source_.store(static_cast<uint8_t>(src), std::memory_order_relaxed);
    setAtMono_.store(monoUs, std::memory_order_relaxed);
    valid_.store(true, std::memory_order_release);
  }
  bool valid() const { return valid_.load(std::memory_order_acquire); }
  int64_t utc(int64_t monoUs) const { return monoUs + offset_.load(std::memory_order_relaxed); }
  TimeSource source() const { return static_cast<TimeSource>(source_.load(std::memory_order_relaxed)); }
  int64_t setAtMono() const { return setAtMono_.load(std::memory_order_relaxed); }

 private:
  std::atomic<int64_t> offset_{0};
  std::atomic<int64_t> setAtMono_{0};
  std::atomic<uint8_t> source_{0};
  std::atomic<bool> valid_{false};
};

}  // namespace dob::astro
