#include "aux.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "devices.h"

namespace dob::hw {

const char* autoModeName(AutoMode m) {
  switch (m) {
    case AutoMode::Off: return "off";
    case AutoMode::On: return "on";
    default: return "auto";
  }
}

AutoMode autoModeFrom(const std::string& s, AutoMode def) {
  if (s == "off") return AutoMode::Off;
  if (s == "on") return AutoMode::On;
  if (s == "auto") return AutoMode::Auto;
  return def;
}

namespace {
// Least-squares slope of y over x.
bool slope(const std::deque<std::pair<double, double>>& pts, double& k, bool logY) {
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  int n = 0;
  for (const auto& p : pts) {
    double y = p.second;
    if (logY) {
      if (y <= 0.3) continue;
      y = std::log(y);
    }
    sx += p.first;
    sy += y;
    sxx += p.first * p.first;
    sxy += p.first * y;
    n++;
  }
  if (n < 4) return false;
  double d = n * sxx - sx * sx;
  if (std::fabs(d) < 1e-9) return false;
  k = (n * sxy - sx * sy) / d;
  return true;
}
}  // namespace

ThermalState ThermalController::update(const ThermalInputs& in) {
  ThermalState s;
  bool haveDelta = std::isfinite(in.mirrorC) && std::isfinite(in.airC);
  s.delta = haveDelta ? in.mirrorC - in.airC : NAN;
  s.dewC = dewPointC(in.airC, in.rh);
  s.spread = std::isfinite(s.dewC) ? in.airC - s.dewC : NAN;
  s.dewRisk = std::isfinite(s.spread) && s.spread < 3.0;

  float fan = 0;
  switch (cfg_.fanMode) {
    case AutoMode::Off:
      s.fanReason = "off";
      break;
    case AutoMode::On:
      fan = cfg_.fanHigh;
      s.fanReason = "on";
      break;
    case AutoMode::Auto:
      if (in.powerCritical) {
        s.fanReason = "battery low";
      } else if (haveDelta) {
        if (s.delta > cfg_.deltaHigh) fanHigh_ = true;
        else if (s.delta < cfg_.deltaHigh - 0.2) fanHigh_ = false;
        if (s.delta < cfg_.deltaOff) fanOn_ = false;
        else if (s.delta > cfg_.deltaOff + 0.2) fanOn_ = true;
        fan = fanOn_ ? (fanHigh_ ? cfg_.fanHigh : cfg_.fanQuiet) : 0.0f;
        s.fanReason = fanOn_ ? (fanHigh_ ? "cooling the mirror" : "keeping the mirror at air temperature")
                             : "mirror at air temperature";
      } else {
        bool on = in.nowS < cfg_.noSensorMinutes * 60.0;
        fan = on ? cfg_.fanHigh : 0.0f;
        s.fanReason = on ? "cool-down timer (no mirror sensor)" : "cool-down timer finished";
      }
      break;
  }
  if (in.fanPaused && fan > 0) {
    fan = 0;
    s.fanReason = "paused";
  }
  if (cfg_.fanOnOff && fan > 0) fan = 1.0f;
  s.fan = std::clamp(fan, 0.0f, 1.0f);

  // Cool-down ETA from an exponential fit of the mirror-air difference.
  if (haveDelta) {
    if (in.nowS - lastHistS_ >= 30.0) {
      hist_.emplace_back(in.nowS, s.delta);
      lastHistS_ = in.nowS;
      while (!hist_.empty() && in.nowS - hist_.front().first > 1200.0) hist_.pop_front();
    }
    if (s.delta <= 0.5) {
      s.coolEtaMin = 0;
    } else {
      double k;
      if (hist_.size() >= 4 && hist_.back().first - hist_.front().first >= 180.0 && slope(hist_, k, true) && k < -1e-5) {
        double tau = -1.0 / k;
        s.coolEtaMin = std::clamp(tau * std::log(s.delta / 0.5) / 60.0, 0.0, 600.0);
      }
    }
  } else {
    hist_.clear();
  }

  float heater = 0;
  switch (cfg_.heaterMode) {
    case AutoMode::Off:
      break;
    case AutoMode::On:
      heater = cfg_.heaterManual;
      break;
    case AutoMode::Auto:
      if (std::isfinite(s.spread)) {
        double p = (cfg_.spreadStart - s.spread) / std::max(0.1, cfg_.spreadStart - cfg_.spreadFull);
        heater = static_cast<float>(std::clamp(p, 0.0, 1.0)) * cfg_.heaterMax;
      } else {
        heater = cfg_.heaterManual;  // no humidity sensor: fixed level
      }
      break;
  }
  if (in.powerCritical) heater = 0;
  s.heater = std::clamp(heater, 0.0f, std::clamp(cfg_.heaterMax, 0.0f, 1.0f));
  return s;
}

const char* batteryTypeName(BatteryType t) {
  switch (t) {
    case BatteryType::Makita18: return "makita18";
    case BatteryType::Pd20: return "usbpd20";
    case BatteryType::LeadAcid12: return "lead12";
    case BatteryType::LiFePO4_12: return "lifepo4_12";
    case BatteryType::Custom: return "custom";
  }
  return "makita18";
}

BatteryType batteryTypeFrom(const std::string& s) {
  if (s == "usbpd20") return BatteryType::Pd20;
  if (s == "lead12") return BatteryType::LeadAcid12;
  if (s == "lifepo4_12") return BatteryType::LiFePO4_12;
  if (s == "custom") return BatteryType::Custom;
  return BatteryType::Makita18;
}

namespace {
double interp(const double (*tab)[2], int n, double v) {
  if (v >= tab[0][0]) return tab[0][1];
  for (int i = 1; i < n; i++) {
    if (v >= tab[i][0]) {
      double f = (v - tab[i][0]) / (tab[i - 1][0] - tab[i][0]);
      return tab[i][1] + f * (tab[i - 1][1] - tab[i][1]);
    }
  }
  return tab[n - 1][1];
}
}  // namespace

int liIonPercent(double cell) {
  static const double tab[][2] = {{4.20, 100}, {4.10, 90}, {4.00, 80}, {3.92, 70}, {3.85, 60}, {3.79, 50}, {3.75, 40},
                                  {3.71, 30},  {3.67, 20}, {3.61, 10}, {3.45, 5},  {3.30, 2},  {3.00, 0}};
  return static_cast<int>(std::lround(interp(tab, 13, cell)));
}

PowerState PowerMonitor::update(double volts, double nowS) {
  PowerState s;
  if (!std::isfinite(volts)) {
    s.source = "unknown";
    filt_ = NAN;
    return s;
  }
  filt_ = std::isfinite(filt_) ? filt_ + 0.1 * (volts - filt_) : volts;
  s.volts = filt_;
  if (filt_ < 6.0) {
    s.source = "usb";
    return s;
  }
  s.present = true;
  int pct = -1;
  switch (cfg_.type) {
    case BatteryType::Makita18:
      pct = liIonPercent(filt_ / 5.0);
      s.source = "battery";
      break;
    case BatteryType::Pd20:
      s.source = "usb-pd";
      break;
    case BatteryType::LeadAcid12: {
      static const double tab[][2] = {{12.7, 100}, {12.5, 80}, {12.3, 60}, {12.1, 40}, {11.9, 20}, {11.8, 10}, {11.5, 0}};
      pct = static_cast<int>(std::lround(interp(tab, 7, filt_)));
      s.source = "battery";
      break;
    }
    case BatteryType::LiFePO4_12: {
      static const double tab[][2] = {{13.6, 100}, {13.3, 90}, {13.2, 70}, {13.1, 40},
                                      {13.0, 30},  {12.9, 20}, {12.8, 10}, {12.0, 0}};
      pct = static_cast<int>(std::lround(interp(tab, 8, filt_)));
      s.source = "battery";
      break;
    }
    case BatteryType::Custom: {
      double span = std::max(0.1, cfg_.customFull - cfg_.customEmpty);
      pct = static_cast<int>(std::lround(std::clamp((filt_ - cfg_.customEmpty) / span, 0.0, 1.0) * 100));
      s.source = "battery";
      break;
    }
  }
  s.percent = pct;
  if (pct >= 0) {
    if (pct <= 5) level_ = 2;
    else if (pct <= 20 && level_ != 2) level_ = 1;
    else if (pct >= 25) level_ = 0;
    else if (level_ == 2 && pct >= 8) level_ = 1;
    if (nowS - lastHistS_ >= 60.0) {
      hist_.emplace_back(nowS, pct);
      lastHistS_ = nowS;
      while (!hist_.empty() && nowS - hist_.front().first > 900.0) hist_.pop_front();
    }
    double k;
    if (hist_.size() >= 4 && slope(hist_, k, false) && k < -0.02 / 60.0) {
      s.etaMin = std::clamp(pct / (-k) / 60.0, 0.0, 6000.0);
    }
  } else if (cfg_.type == BatteryType::Pd20) {
    level_ = filt_ < 18.0 ? 1 : 0;
  }
  s.level = level_;
  return s;
}

int ledIndex(int x, int y, const LedConfig& cfg) {
  int X = x, Y = y;
  if (cfg.flipX) X = 7 - X;
  if (cfg.flipY) Y = 7 - Y;
  int px = X, py = Y;
  switch (cfg.rotation) {
    case 90: px = 7 - Y; py = X; break;
    case 180: px = 7 - X; py = 7 - Y; break;
    case 270: px = Y; py = 7 - X; break;
    default: break;
  }
  if (cfg.serpentine && (py & 1)) return py * 8 + (7 - px);
  return py * 8 + px;
}

int renderRadar(const RadarInput& in, const LedConfig& cfg, uint8_t* grb, int maxLeds) {
  int n = std::min(kMatrixLeds + std::max(0, cfg.trayCount), maxLeds);
  std::memset(grb, 0, static_cast<size_t>(n) * 3);
  auto setRed = [&](int x, int y, uint8_t level) {
    if (x < 0 || x > 7 || y < 0 || y > 7) return;
    int i = ledIndex(x, y, cfg);
    if (i < n) grb[i * 3 + 1] = std::max(grb[i * 3 + 1], level);
  };
  uint8_t bright = std::max<uint8_t>(1, cfg.brightness);
  uint8_t dim = std::max<uint8_t>(1, static_cast<uint8_t>(bright / 4));
  if (in.test) {
    setRed(3, 3, dim); setRed(4, 3, dim); setRed(3, 4, dim); setRed(4, 4, dim);
    setRed(7, 3, bright); setRed(7, 4, bright); setRed(6, 3, bright); setRed(6, 4, bright);  // right = +azimuth
    setRed(3, 0, bright); setRed(4, 0, bright);                                               // top = +altitude
  } else if (in.show && in.dist > in.fieldRadius) {
    double fr = std::max(0.02, in.fieldRadius);
    double dx = in.dAz * std::cos(in.alt * 3.14159265358979 / 180.0);
    double dy = in.dAlt;
    double ang = std::atan2(dy, dx);
    double f = std::log(std::max(in.dist, fr) / fr) / std::log(30.0 / fr);
    double r = 3.5 * std::clamp(f, 0.3, 1.0);
    double px = 3.5 + r * std::cos(ang);
    double py = 3.5 - r * std::sin(ang);
    int ix = std::clamp(static_cast<int>(std::floor(px + 0.5 - 1e-9)), 0, 7);
    int iy = std::clamp(static_cast<int>(std::floor(py + 0.5 - 1e-9)), 0, 7);
    setRed(3, 3, dim); setRed(4, 3, dim); setRed(3, 4, dim); setRed(4, 4, dim);
    bool close = in.dist < 3 * fr;
    bool on = !close || ((in.nowMs / 250) % 2 == 0);
    if (on) setRed(ix, iy, bright);
  }
  for (int i = kMatrixLeds; i < n; i++) grb[i * 3 + 1] = cfg.trayLevel;
  return n;
}

}  // namespace dob::hw
