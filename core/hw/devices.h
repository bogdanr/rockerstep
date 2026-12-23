// Device protocols and sensor maths that don't depend on the platform:
// MT6835 encoder frames, TMC2209 datagrams and register values, AM2302 decoding, NTC and battery
// dividers, dew point, encoder channel conversion.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../util/units.h"

namespace dob::hw {

// ---------------- MT6835 (21-bit magnetic encoder, SPI mode 3) ----------------
namespace mt6835 {
constexpr uint32_t kCounts = 1u << 21;
constexpr uint8_t kStatusOverspeed = 0x01;
constexpr uint8_t kStatusWeakField = 0x02;
constexpr uint8_t kStatusUnderVolt = 0x04;
// 6-byte burst-read of the angle registers 0x003..0x006.
void buildAngleRequest(uint8_t tx[6]);
uint8_t crc8(const uint8_t* data, int len);  // poly 0x07, init 0, MSB first
struct Reading {
  uint32_t raw = 0;     // 0 .. 2^21-1
  uint8_t status = 0;   // overspeed / weak field / under-voltage bits
  bool crcOk = false;
};
Reading decodeAngle(const uint8_t rx[6]);
// For simulators: the bytes a sensor would clock out.
void encodeAngle(uint32_t raw, uint8_t status, uint8_t rx[6]);
}  // namespace mt6835

// ---------------- TMC2209 (UART, write-only on the E4) ----------------
namespace tmc2209 {
constexpr uint8_t kGCONF = 0x00, kIHOLD_IRUN = 0x10, kTPOWERDOWN = 0x11, kTPWMTHRS = 0x13, kVACTUAL = 0x22,
                  kCHOPCONF = 0x6C, kPWMCONF = 0x70;
uint8_t crc(const uint8_t* data, int len);
void writeDatagram(uint8_t addr, uint8_t reg, uint32_t value, uint8_t out[8]);
// Parses a write datagram (for the simulator and tests). Returns false on bad sync/CRC.
bool parseWrite(const uint8_t in[8], uint8_t& addr, uint8_t& reg, uint32_t& value);

struct DriverConfig {
  uint8_t address = 0;
  int microsteps = 32;        // 1..256, power of two
  double runMa = 500;         // RMS currents
  double holdMa = 250;
  double slewMa = 700;
  double rsense = 0.11;       // ohm (E4: R110 read on the board)
  bool stealthChop = false;   // false = spreadCycle
  bool off = false;           // bridges off: no current at all, the motor turns freely
  bool doubleEdge = true;     // step on both edges (the step pin toggles once per step)
};
struct Currents {
  int irun = 0, ihold = 0, islew = 0;  // 0..31
  bool vsense = false;
  double runMa = 0, holdMa = 0, slewMa = 0;  // what the driver will actually deliver (RMS)
};
Currents computeCurrents(const DriverConfig& c);
int mresFor(int microsteps);  // MRES field value
// Full register set to write (in order). `slewing` picks the slew run current.
std::vector<std::pair<uint8_t, uint32_t>> registers(const DriverConfig& c, bool slewing);
}  // namespace tmc2209

// ---------------- AM2302 / DHT22 ----------------
namespace am2302 {
struct Reading {
  bool ok = false;
  double humidity = 0;  // %
  double tempC = 0;
  std::string error;
};
// levels[i] is the line level during durUs[i], in time order, starting anywhere before the
// sensor's 80 us low/high response.
Reading decode(const uint8_t* levels, const uint16_t* durUs, int n);
// For simulators: produce the pulse train for a reading.
int encode(double humidity, double tempC, uint8_t* levels, uint16_t* durUs, int max);
}  // namespace am2302

// ---------------- Thermistor on a pulled-up ADC input ----------------
struct NtcConfig {
  double r25 = 10000;      // ohm at 25 C
  double beta = 3950;
  double rParallel = 10000;  // fixed resistor across the NTC in the plug (0 = none)
  double rPullup = 4700;     // on the board, to vRef
  double vRef = 3.3;
};
// Returns NaN when the sensor is missing or shorted.
double ntcTempC(const NtcConfig& c, double volts);
double ntcVolts(const NtcConfig& c, double tempC);  // inverse, for simulators

// ---------------- Battery divider on a pulled-up ADC input ----------------
struct DividerConfig {
  double rTop = 22000;     // battery + to the pin
  double rBottom = 2200;   // pin to ground
  double rPullup = 4700;   // on the board, to vRef
  double vRef = 3.3;
  double calib = 1.0;      // user correction factor
};
double batteryVolts(const DividerConfig& c, double pinVolts);  // NaN if the divider is missing
double dividerPinVolts(const DividerConfig& c, double battVolts);

// ---------------- Air ----------------
double dewPointC(double tempC, double rhPercent);  // Magnus formula

// ---------------- Encoder channel: raw counts -> calibrated, unwrapped axis angle ----------------
struct EncoderCalib {
  bool reverse = false;    // raw angle increases when the axis angle decreases
  double zero = 0;         // raw angle (rad) where the axis angle is 0
  bool wrapAxis = true;    // azimuth: unwrap across turns; altitude: map to [-pi, pi)
  // Linearity correction: axis += sum(c_k cos(k*a) + s_k sin(k*a)), k = 1..n, a = axis angle.
  std::vector<double> harmCos, harmSin;
};
class EncoderChannel {
 public:
  void setCalib(const EncoderCalib& c) { cal_ = c; initialized_ = false; }
  const EncoderCalib& calib() const { return cal_; }
  // Feeds a reading; returns true if the angle is valid.
  bool update(const mt6835::Reading& r);
  double angle() const { return angle_; }    // radians
  double rawAngle() const { return raw_; }   // radians 0..2pi
  bool ok() const { return ok_; }
  uint32_t crcErrors() const { return crcErrors_; }
  uint32_t badStatus() const { return badStatus_; }
  uint32_t reads() const { return reads_; }
  uint8_t lastStatus() const { return lastStatus_; }
  // Raw angle that corresponds to an axis angle (used to set the zero from the current position).
  static double zeroFor(double rawAngle, bool reverse, double axisAngle) {
    return wrap2Pi(rawAngle - (reverse ? -axisAngle : axisAngle));
  }

 private:
  EncoderCalib cal_;
  bool initialized_ = false;
  bool ok_ = false;
  double angle_ = 0, raw_ = 0, lastWrapped_ = 0;
  int64_t turns_ = 0;
  uint32_t crcErrors_ = 0, badStatus_ = 0, reads_ = 0;
  int consecutiveBad_ = 0;
  uint8_t lastStatus_ = 0;
};

}  // namespace dob::hw
