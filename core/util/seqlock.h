// Single-writer sequence lock for passing small structs between tasks/cores without blocking the reader.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace dob {

template <typename T>
class SeqLock {
  static_assert(std::is_trivially_copyable_v<T>, "SeqLock needs a trivially copyable type");

 public:
  void store(const T& v) {
    uint32_t s = seq_.load(std::memory_order_relaxed);
    seq_.store(s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(static_cast<void*>(&data_), &v, sizeof(T));
    std::atomic_thread_fence(std::memory_order_release);
    seq_.store(s + 2, std::memory_order_release);
  }
  T load() const {
    T out;
    for (int tries = 0; tries < 1000; tries++) {
      uint32_t s1 = seq_.load(std::memory_order_acquire);
      if (s1 & 1u) continue;
      std::memcpy(static_cast<void*>(&out), static_cast<const void*>(&data_), sizeof(T));
      std::atomic_thread_fence(std::memory_order_acquire);
      uint32_t s2 = seq_.load(std::memory_order_relaxed);
      if (s1 == s2) return out;
    }
    std::memcpy(static_cast<void*>(&out), static_cast<const void*>(&data_), sizeof(T));
    return out;
  }
  uint32_t version() const { return seq_.load(std::memory_order_acquire); }

 private:
  std::atomic<uint32_t> seq_{0};
  T data_{};
};

}  // namespace dob
