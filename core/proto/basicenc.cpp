#include "basicenc.h"

#include <cmath>
#include <cstdio>

namespace dob::proto {

BasicEncoder::BasicEncoder(app::App& app) : app_(app) {}

int BasicEncoder::toCounts(double a, int counts) {
  if (counts < 1) counts = 1;
  double c = std::floor(wrap2Pi(a) / kTwoPi * counts + 0.5);
  long v = static_cast<long>(c) % counts;
  if (v < 0) v += counts;
  return static_cast<int>(v);
}

int BasicEncoder::counts() {
  // The setting rarely changes; re-read it once a second instead of on every poll.
  int64_t now = app_.hal().monoUs();
  if (countsAtUs_ < 0 || now - countsAtUs_ > 1000000) {
    counts_ = app_.settings().encoderCounts;
    countsAtUs_ = now;
  }
  return counts_;
}

void BasicEncoder::feed(const char* data, size_t n, std::string& out) {
  char b[48];
  for (size_t i = 0; i < n; i++) {
    switch (data[i]) {
      case 'Q': {
        motion::MountSnapshot s = app_.mount().snapshot();
        int c = counts();
        std::snprintf(b, sizeof(b), "+%05d\t+%05d\r", toCounts(s.axes[0].enc, c), toCounts(s.axes[1].enc, c));
        out += b;
        break;
      }
      case 'H': {
        int c = counts();
        std::snprintf(b, sizeof(b), "%05d-%05d\r\n", c, c);
        out += b;
        break;
      }
      case 'V':
        out += "Rockerstep\r";
        break;
      default:
        break;
    }
  }
}

}  // namespace dob::proto
