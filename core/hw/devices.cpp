#include "devices.h"

#include <algorithm>
#include <cmath>

namespace dob::hw {

// ---------------- MT6835 ----------------
namespace mt6835 {

void buildAngleRequest(uint8_t tx[6]) {
  tx[0] = 0xA0;  // burst read (0b1010) | address bits 11..8
  tx[1] = 0x03;  // address 0x003 (ANGLE[20:13])
  tx[2] = tx[3] = tx[4] = tx[5] = 0;
}

uint8_t crc8(const uint8_t* data, int len) {
  uint8_t crc = 0;
  for (int i = 0; i < len; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
  }
  return crc;
}

Reading decodeAngle(const uint8_t rx[6]) {
  Reading r;
  r.raw = (static_cast<uint32_t>(rx[2]) << 13) | (static_cast<uint32_t>(rx[3]) << 5) | (rx[4] >> 3);
  r.status = rx[4] & 0x07;
  bool allZero = (rx[2] | rx[3] | rx[4] | rx[5]) == 0;
  bool allOnes = (rx[2] & rx[3] & rx[4] & rx[5]) == 0xFF;
  r.crcOk = !allZero && !allOnes && crc8(rx + 2, 3) == rx[5];
  return r;
}

void encodeAngle(uint32_t raw, uint8_t status, uint8_t rx[6]) {
  raw &= kCounts - 1;
  rx[0] = rx[1] = 0;
  rx[2] = static_cast<uint8_t>(raw >> 13);
  rx[3] = static_cast<uint8_t>((raw >> 5) & 0xFF);
  rx[4] = static_cast<uint8_t>(((raw & 0x1F) << 3) | (status & 0x07));
  rx[5] = crc8(rx + 2, 3);
}

}  // namespace mt6835

// ---------------- TMC2209 ----------------
namespace tmc2209 {

uint8_t crc(const uint8_t* data, int len) {
  uint8_t c = 0;
  for (int i = 0; i < len; i++) {
    uint8_t b = data[i];
    for (int j = 0; j < 8; j++) {
      if (((c >> 7) ^ (b & 0x01)) != 0) {
        c = static_cast<uint8_t>((c << 1) ^ 0x07);
      } else {
        c = static_cast<uint8_t>(c << 1);
      }
      b >>= 1;
    }
  }
  return c;
}

void writeDatagram(uint8_t addr, uint8_t reg, uint32_t value, uint8_t out[8]) {
  out[0] = 0x05;
  out[1] = addr;
  out[2] = static_cast<uint8_t>(reg | 0x80);
  out[3] = static_cast<uint8_t>(value >> 24);
  out[4] = static_cast<uint8_t>(value >> 16);
  out[5] = static_cast<uint8_t>(value >> 8);
  out[6] = static_cast<uint8_t>(value);
  out[7] = crc(out, 7);
}

bool parseWrite(const uint8_t in[8], uint8_t& addr, uint8_t& reg, uint32_t& value) {
  if ((in[0] & 0x0F) != 0x05) return false;
  if ((in[2] & 0x80) == 0) return false;
  if (crc(in, 7) != in[7]) return false;
  addr = in[1];
  reg = in[2] & 0x7F;
  value = (static_cast<uint32_t>(in[3]) << 24) | (static_cast<uint32_t>(in[4]) << 16) |
          (static_cast<uint32_t>(in[5]) << 8) | in[6];
  return true;
}

int mresFor(int microsteps) {
  switch (microsteps) {
    case 256: return 0;
    case 128: return 1;
    case 64: return 2;
    case 32: return 3;
    case 16: return 4;
    case 8: return 5;
    case 4: return 6;
    case 2: return 7;
    case 1: return 8;
    default: return 3;
  }
}

Currents computeCurrents(const DriverConfig& c) {
  Currents out;
  const double rs = std::max(0.02, c.rsense) + 0.02;
  const double imax1 = 0.180 / rs / std::sqrt(2.0) * 1000.0;  // mA RMS at CS = 31, vsense = 1
  const double imax0 = 0.325 / rs / std::sqrt(2.0) * 1000.0;
  double need = std::max(std::max(c.runMa, c.slewMa), c.holdMa);
  out.vsense = need <= imax1 * 0.99;
  double imax = out.vsense ? imax1 : imax0;
  auto cs = [&](double ma) {
    int v = static_cast<int>(std::lround(32.0 * std::max(0.0, ma) / imax)) - 1;
    return std::clamp(v, 0, 31);
  };
  out.irun = cs(c.runMa);
  out.ihold = cs(c.holdMa);
  out.islew = cs(c.slewMa);
  if (c.holdMa <= 0) out.ihold = 0;
  out.runMa = (out.irun + 1) / 32.0 * imax;
  out.holdMa = c.holdMa <= 0 ? 0 : (out.ihold + 1) / 32.0 * imax;
  out.slewMa = (out.islew + 1) / 32.0 * imax;
  return out;
}

std::vector<std::pair<uint8_t, uint32_t>> registers(const DriverConfig& c, bool slewing) {
  Currents cur = computeCurrents(c);
  std::vector<std::pair<uint8_t, uint32_t>> r;
  uint32_t gconf = (1u << 6) | (1u << 7) | (1u << 8);  // pdn_disable, mstep_reg_select, multistep_filt
  if (!c.stealthChop) gconf |= (1u << 2);               // en_SpreadCycle
  r.emplace_back(kGCONF, gconf);
  uint32_t irun = static_cast<uint32_t>(slewing ? cur.islew : cur.irun);
  r.emplace_back(kIHOLD_IRUN, static_cast<uint32_t>(cur.ihold) | (irun << 8) | (6u << 16));
  r.emplace_back(kTPOWERDOWN, 20u);
  uint32_t chop = (c.off ? 0u : 3u) | (4u << 4) | (1u << 7) | (2u << 15) | (static_cast<uint32_t>(cur.vsense) << 17) |
                  (static_cast<uint32_t>(mresFor(c.microsteps)) << 24) | (1u << 28) |
                  (static_cast<uint32_t>(c.doubleEdge) << 29);
  r.emplace_back(kCHOPCONF, chop);
  r.emplace_back(kPWMCONF, 0xC10D0024u);
  r.emplace_back(kTPWMTHRS, 0u);
  r.emplace_back(kVACTUAL, 0u);
  return r;
}

}  // namespace tmc2209

// ---------------- AM2302 ----------------
namespace am2302 {

namespace {
bool inRange(uint16_t v, int lo, int hi) { return v >= lo && v <= hi; }
}  // namespace

Reading decode(const uint8_t* levels, const uint16_t* durUs, int n) {
  Reading out;
  // Merge consecutive entries with the same level.
  std::vector<uint8_t> lv;
  std::vector<uint16_t> du;
  for (int i = 0; i < n; i++) {
    if (durUs[i] == 0) continue;
    if (!lv.empty() && lv.back() == (levels[i] ? 1 : 0)) {
      du.back() = static_cast<uint16_t>(std::min(65535, du.back() + durUs[i]));
    } else {
      lv.push_back(levels[i] ? 1 : 0);
      du.push_back(durUs[i]);
    }
  }
  int m = static_cast<int>(lv.size());
  for (int s = 0; s + 1 + 80 <= m; s++) {
    if (lv[s] != 0 || !inRange(du[s], 50, 120) || lv[s + 1] != 1 || !inRange(du[s + 1], 50, 120)) continue;
    uint8_t bytes[5] = {0, 0, 0, 0, 0};
    bool bad = false;
    for (int b = 0; b < 40; b++) {
      int lo = s + 2 + 2 * b;
      int hi = lo + 1;
      if (hi >= m || lv[lo] != 0 || lv[hi] != 1 || !inRange(du[lo], 25, 100)) {
        // The final bit's high time may run into the idle line; accept a long last high.
        if (b == 39 && hi < m && lv[lo] == 0 && lv[hi] == 1) {
        } else {
          bad = true;
          break;
        }
      }
      if (!inRange(du[hi], 10, 100) && b != 39) {
        bad = true;
        break;
      }
      int bit = du[hi] > 48 ? 1 : 0;
      bytes[b / 8] = static_cast<uint8_t>((bytes[b / 8] << 1) | bit);
    }
    if (bad) continue;
    uint8_t sum = static_cast<uint8_t>(bytes[0] + bytes[1] + bytes[2] + bytes[3]);
    if (sum != bytes[4]) {
      out.error = "checksum";
      return out;
    }
    out.humidity = ((bytes[0] << 8) | bytes[1]) / 10.0;
    int t = ((bytes[2] & 0x7F) << 8) | bytes[3];
    out.tempC = (bytes[2] & 0x80 ? -t : t) / 10.0;
    if (out.humidity > 100.0 || out.tempC < -40 || out.tempC > 80) {
      out.error = "out of range";
      return out;
    }
    out.ok = true;
    return out;
  }
  out.error = m < 82 ? "no response" : "bad timing";
  return out;
}

int encode(double humidity, double tempC, uint8_t* levels, uint16_t* durUs, int max) {
  int h = static_cast<int>(std::lround(humidity * 10));
  int t = static_cast<int>(std::lround(std::fabs(tempC) * 10));
  uint8_t b[5];
  b[0] = static_cast<uint8_t>(h >> 8);
  b[1] = static_cast<uint8_t>(h & 0xFF);
  b[2] = static_cast<uint8_t>(((t >> 8) & 0x7F) | (tempC < 0 ? 0x80 : 0));
  b[3] = static_cast<uint8_t>(t & 0xFF);
  b[4] = static_cast<uint8_t>(b[0] + b[1] + b[2] + b[3]);
  int n = 0;
  auto put = [&](uint8_t l, uint16_t d) {
    if (n < max) {
      levels[n] = l;
      durUs[n] = d;
      n++;
    }
  };
  put(1, 30);
  put(0, 80);
  put(1, 80);
  for (int i = 0; i < 40; i++) {
    int bit = (b[i / 8] >> (7 - i % 8)) & 1;
    put(0, 50);
    put(1, bit ? 70 : 26);
  }
  put(0, 50);
  put(1, 100);
  return n;
}

}  // namespace am2302

// ---------------- NTC ----------------
double ntcTempC(const NtcConfig& c, double v) {
  if (!(v > 0.02 && v < c.vRef - 0.02)) return NAN;
  double reff = c.rPullup * v / (c.vRef - v);
  double r = reff;
  if (c.rParallel > 0) {
    if (reff >= c.rParallel * 0.995) return NAN;  // sensor missing (only the parallel resistor)
    r = 1.0 / (1.0 / reff - 1.0 / c.rParallel);
  }
  if (r < 10 || r > 1e7) return NAN;
  double invT = 1.0 / 298.15 + std::log(r / c.r25) / c.beta;
  double t = 1.0 / invT - 273.15;
  if (t < -40 || t > 90) return NAN;
  return t;
}

double ntcVolts(const NtcConfig& c, double tempC) {
  double r = c.r25 * std::exp(c.beta * (1.0 / (tempC + 273.15) - 1.0 / 298.15));
  double reff = c.rParallel > 0 ? r * c.rParallel / (r + c.rParallel) : r;
  return c.vRef * reff / (reff + c.rPullup);
}

// ---------------- Battery divider ----------------
double batteryVolts(const DividerConfig& c, double pin) {
  if (!std::isfinite(pin)) return NAN;
  double vth = c.vRef * c.rBottom / (c.rBottom + c.rPullup);
  double rth = c.rBottom * c.rPullup / (c.rBottom + c.rPullup);
  if (pin > c.vRef - 0.15) return NAN;  // no divider fitted: the input floats up to the pull-up
  double vb = vth + (pin - vth) * (rth + c.rTop) / rth;
  if (vb < 0) vb = 0;
  return vb * c.calib;
}

double dividerPinVolts(const DividerConfig& c, double vb) {
  double vth = c.vRef * c.rBottom / (c.rBottom + c.rPullup);
  double rth = c.rBottom * c.rPullup / (c.rBottom + c.rPullup);
  return vth + (vb / c.calib - vth) * rth / (rth + c.rTop);
}

double dewPointC(double t, double rh) {
  if (!(rh > 0) || !std::isfinite(t)) return NAN;
  const double b = 17.62, c = 243.12;
  double g = std::log(std::min(rh, 100.0) / 100.0) + b * t / (c + t);
  return c * g / (b - g);
}

// ---------------- Encoder channel ----------------
bool EncoderChannel::update(const mt6835::Reading& r) {
  reads_++;
  lastStatus_ = r.status;
  bool valid = r.crcOk && !(r.status & (mt6835::kStatusWeakField | mt6835::kStatusUnderVolt));
  if (!r.crcOk) crcErrors_++;
  if (r.crcOk && (r.status & (mt6835::kStatusWeakField | mt6835::kStatusUnderVolt))) badStatus_++;
  double raw = r.raw * (kTwoPi / mt6835::kCounts);
  double a = wrapPi(cal_.reverse ? -(raw - cal_.zero) : (raw - cal_.zero));
  if (valid && initialized_) {
    // Reject single implausible jumps (a corrupted frame that passed the CRC).
    double d = wrapPi(a - lastWrapped_);
    if (std::fabs(d) > 10 * kDeg && consecutiveBad_ < 3) valid = false;
  }
  if (!valid) {
    if (++consecutiveBad_ >= 25) ok_ = false;
    return false;
  }
  consecutiveBad_ = 0;
  raw_ = raw;
  double axis;
  if (cal_.wrapAxis) {
    if (!initialized_) {
      turns_ = 0;
    } else {
      double d = a - lastWrapped_;
      if (d > kPi) turns_--;
      else if (d < -kPi) turns_++;
    }
    axis = a + kTwoPi * static_cast<double>(turns_);
  } else {
    axis = a;
  }
  lastWrapped_ = a;
  initialized_ = true;
  size_t n = std::min(cal_.harmCos.size(), cal_.harmSin.size());
  for (size_t k = 0; k < n; k++) {
    double kk = static_cast<double>(k + 1);
    axis += cal_.harmCos[k] * std::cos(kk * a) + cal_.harmSin[k] * std::sin(kk * a);
  }
  angle_ = axis;
  ok_ = true;
  return true;
}

}  // namespace dob::hw
