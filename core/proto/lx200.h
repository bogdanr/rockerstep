// Meade LX200 protocol (Classic/Autostar dialect plus common OnStep extensions) for SkySafari,
// Stellarium, INDI and other planetarium programs. One Lx200 object per TCP connection: it takes the
// received bytes and returns the reply bytes; everything else goes through app::App.
//
// Coordinates are apparent (JNow) unless settings.lx200J2000 is set. Longitudes on the wire are
// west-positive (Meade), internally east-positive.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include "../app/app.h"

namespace dob::proto {

class Lx200 {
 public:
  explicit Lx200(app::App& app);

  // Processes received bytes (commands may be split across calls or several per call) and appends
  // the replies to `out`.
  void feed(const char* data, size_t n, std::string& out);
  // The connection closed: stops a move (:Mn# etc.) that this client started and did not stop.
  void disconnected();
  bool moving() const { return moveAz_ != 0 || moveAlt_ != 0; }

  // Wire formats (public for tests). Hours / degrees in, text out (without the trailing '#').
  static std::string formatRa(double hours, bool high);       // HH:MM:SS or HH:MM.T
  static std::string formatDec(double deg, bool high);        // sDD*MM:SS or sDD*MM
  static std::string formatAz(double deg, bool high);         // DDD*MM:SS or DDD*MM
  static std::string formatHms(double hours);                 // HH:MM:SS (time of day, sidereal time)
  static std::string formatLat(double deg);                   // sDD*MM
  static std::string formatLonWest(double eastDeg);           // sDDD*MM, west positive
  static std::string formatUtcOffset(double meadeHours);      // sHH or sHH.H
  // Parsers accept the usual separators (':', '*', 0xDF, the UTF-8 degree sign, '\'') and an
  // optional leading space. Return false for malformed or out-of-range values.
  static bool parseRa(std::string_view s, double& hours);
  static bool parseDec(std::string_view s, double& deg);       // -90..90
  static bool parseAz(std::string_view s, double& deg);        // 0..360
  static bool parseLat(std::string_view s, double& deg);       // -90..90
  static bool parseLonWest(std::string_view s, double& eastDeg);  // unsigned: west 0..360; signed: + west
  static bool parseTime(std::string_view s, int& h, int& m, int& sec);
  static bool parseDate(std::string_view s, int& y, int& mo, int& d);   // MM/DD/YY
  static bool parseUtcOffset(std::string_view s, double& meadeHours);  // sHH or sHH.H

 private:
  void command(std::string_view cmd, std::string& out);  // without the ':' and the '#'
  void applyMoves();
  void applyTime();
  double rateRadPerSec() const;
  double tzHoursEast();  // local time = UTC + this
  void localTime(int& y, int& mo, int& d, int& h, int& mi, int& s);

  app::App& app_;
  std::string cmd_;
  bool inCmd_ = false;
  bool overflow_ = false;
  bool high_ = true;
  // Target set with :Sr/:Sd (hours / degrees, in the configured epoch) and :Sa/:Sz.
  double raH_ = 0, decD_ = 0;
  bool haveRa_ = false, haveDec_ = false;
  double tAltD_ = 0, tAzD_ = 0;
  bool haveAlt_ = false, haveAz_ = false;
  int rate_ = 2;               // 0 guide, 1 centre, 2 find, 3 slew
  int moveAz_ = 0, moveAlt_ = 0;
  // Date/time/offset received from the client (combined into UTC once all three are known).
  int dy_ = 0, dmo_ = 0, dd_ = 0, th_ = 0, tmi_ = 0, ts_ = 0;
  double offsetH_ = 0;         // Meade sign: hours to add to local time to get UTC
  bool haveDate_ = false, haveTime_ = false, haveOffset_ = false;
  int unknownLogged_ = 0;
};

}  // namespace dob::proto
