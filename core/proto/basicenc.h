// "Basic Encoder System" protocol (Tangent / BBox style digital setting circles), used by SkySafari for
// push-to: the app asks for the raw encoder counts and does the sky maths itself.
//   Q -> "+AAAAA\t+BBBBB\r"  azimuth then altitude counts, 0..N-1
//   H -> "NNNNN-NNNNN\r\n"   counts per turn (N = settings.encoderCounts)
//   V -> "Rockerstep\r"
// Every other character is ignored.
#pragma once
#include <cstdint>
#include <string>

#include "../app/app.h"

namespace dob::proto {

class BasicEncoder {
 public:
  explicit BasicEncoder(app::App& app);
  void feed(const char* data, size_t n, std::string& out);

  // Encoder angle (rad, any range) -> count in 0..counts-1.
  static int toCounts(double angleRad, int counts);

 private:
  int counts();
  app::App& app_;
  int counts_ = 36000;
  int64_t countsAtUs_ = -1;
};

}  // namespace dob::proto
