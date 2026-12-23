// Telescope protocols (LX200, Basic Encoder, ASCOM Alpaca) against the simulated telescope.
#include <cmath>
#include <cstdio>
#include <string>

#include "proto/alpaca.h"
#include "proto/basicenc.h"
#include "proto/lx200.h"
#include "sim_util.h"
#include "test.h"

using namespace dob;
using namespace simtest;
using proto::Lx200;

namespace {

std::string lx(Lx200& s, const std::string& in) {
  std::string out;
  s.feed(in.data(), in.size(), out);
  return out;
}

std::string target(double raH, double decD) {
  return ":Sr " + Lx200::formatRa(raH, true) + "#:Sd " + Lx200::formatDec(decD, true) + "#";
}

// Angle between two RA/Dec positions given as LX200 strings (high precision), in arcminutes.
double lxSeparation(const std::string& ra, const std::string& dec, double raH, double decD) {
  double r, d;
  if (!Lx200::parseRa(ra.substr(0, ra.size() - 1), r) || !Lx200::parseDec(dec.substr(0, dec.size() - 1), d)) return 1e9;
  Vec3 a = vecFromAngles(r * kHourAngle, d * kDeg), b = vecFromAngles(raH * kHourAngle, decD * kDeg);
  return angleBetween(a, b) / kArcmin;
}

}  // namespace

// ---------------------------------------------------------------- LX200 wire formats

TEST("lx200: coordinate, time and site formats") {
  CHECK_EQ_STR(Lx200::formatRa(12.5824, true), "12:34:57");
  CHECK_EQ_STR(Lx200::formatRa(12.5824, false), "12:34.9");
  CHECK_EQ_STR(Lx200::formatRa(23.99999, true), "00:00:00");  // rounds over midnight
  CHECK_EQ_STR(Lx200::formatRa(-1.0, true), "23:00:00");
  CHECK_EQ_STR(Lx200::formatRa(5.9999, false), "06:00.0");
  CHECK_EQ_STR(Lx200::formatDec(-5.305, true), "-05*18:18");
  CHECK_EQ_STR(Lx200::formatDec(-5.305, false), "-05*18");
  CHECK_EQ_STR(Lx200::formatDec(-0.5, true), "-00*30:00");
  CHECK_EQ_STR(Lx200::formatDec(-0.00001, true), "+00*00:00");
  CHECK_EQ_STR(Lx200::formatDec(89.99999, true), "+90*00:00");
  CHECK_EQ_STR(Lx200::formatDec(45.999999, false), "+46*00");
  CHECK_EQ_STR(Lx200::formatAz(359.99999, true), "000*00:00");
  CHECK_EQ_STR(Lx200::formatAz(-90, false), "270*00");
  CHECK_EQ_STR(Lx200::formatAz(123.5, true), "123*30:00");
  CHECK_EQ_STR(Lx200::formatLat(44.43), "+44*26");
  CHECK_EQ_STR(Lx200::formatLat(-33.87), "-33*52");
  CHECK_EQ_STR(Lx200::formatLonWest(26.1), "-026*06");   // Bucharest, 26 deg 06' east
  CHECK_EQ_STR(Lx200::formatLonWest(-71.06), "+071*04");  // Boston, west positive
  CHECK_EQ_STR(Lx200::formatUtcOffset(-2), "-02");
  CHECK_EQ_STR(Lx200::formatUtcOffset(-5.5), "-05.5");
  CHECK_EQ_STR(Lx200::formatUtcOffset(0), "+00");
  CHECK_EQ_STR(Lx200::formatUtcOffset(9.5), "+09.5");
  CHECK_EQ_STR(Lx200::formatHms(17.25), "17:15:00");
}

TEST("lx200: parsing accepts the usual separators and rejects bad values") {
  double v;
  CHECK(Lx200::parseRa("12:34:56", v) && std::fabs(v - (12 + 34 / 60.0 + 56 / 3600.0)) < 1e-9);
  CHECK(Lx200::parseRa(" 12:34.5", v) && std::fabs(v - (12 + 34.5 / 60.0)) < 1e-9);
  CHECK(Lx200::parseRa("01:02:03.5", v) && std::fabs(v - (1 + 2 / 60.0 + 3.5 / 3600.0)) < 1e-9);
  CHECK(!Lx200::parseRa("24:00:00", v));
  CHECK(!Lx200::parseRa("12:60:00", v));
  CHECK(!Lx200::parseRa("+12:00:00", v));
  CHECK(!Lx200::parseRa("12", v));
  CHECK(!Lx200::parseRa("12:3x:00", v));
  CHECK(Lx200::parseDec("+45*30:15", v) && std::fabs(v - (45 + 30 / 60.0 + 15 / 3600.0)) < 1e-9);
  CHECK(Lx200::parseDec("-05*18", v) && std::fabs(v + (5 + 18 / 60.0)) < 1e-9);
  CHECK(Lx200::parseDec("-00*30:00", v) && std::fabs(v + 0.5) < 1e-9);
  CHECK(Lx200::parseDec("+45:30:15", v) && v > 45.5);
  CHECK(Lx200::parseDec("+45\xdf" "30:15", v) && v > 45.5);
  CHECK(Lx200::parseDec("+45\xc2\xb0" "30'15\"", v) && v > 45.5);
  CHECK(Lx200::parseDec("45*30", v) && std::fabs(v - 45.5) < 1e-9);
  CHECK(!Lx200::parseDec("+91*00:00", v));
  CHECK(!Lx200::parseDec("+45*61:00", v));
  CHECK(!Lx200::parseDec("+45", v));
  CHECK(!Lx200::parseDec("", v));
  CHECK(!Lx200::parseDec("abc", v));
  CHECK(Lx200::parseAz("123*45:00", v) && std::fabs(v - 123.75) < 1e-9);
  CHECK(Lx200::parseAz("360*00", v) && v == 0);
  CHECK(!Lx200::parseAz("400*00", v));
  CHECK(!Lx200::parseAz("-10*00", v));
  CHECK(Lx200::parseLonWest("333*54", v) && std::fabs(v - 26.1) < 1e-9);   // unsigned: west 0..360
  CHECK(Lx200::parseLonWest("-026*06", v) && std::fabs(v - 26.1) < 1e-9);  // signed: minus = east
  CHECK(Lx200::parseLonWest("+080*00", v) && std::fabs(v + 80) < 1e-9);
  CHECK(Lx200::parseLonWest("080*00", v) && std::fabs(v + 80) < 1e-9);
  CHECK(!Lx200::parseLonWest("+190*00", v));
  CHECK(Lx200::parseLat("+44*26", v) && std::fabs(v - (44 + 26 / 60.0)) < 1e-9);
  int h, m, s, y, mo, d;
  CHECK(Lx200::parseTime("20:15:30", h, m, s) && h == 20 && m == 15 && s == 30);
  CHECK(Lx200::parseTime("07:05", h, m, s) && h == 7 && m == 5 && s == 0);
  CHECK(!Lx200::parseTime("24:00:00", h, m, s));
  CHECK(Lx200::parseDate("12/10/26", y, mo, d) && y == 2026 && mo == 12 && d == 10);
  CHECK(Lx200::parseDate("02/29/28", y, mo, d));
  CHECK(!Lx200::parseDate("02/29/27", y, mo, d));
  CHECK(!Lx200::parseDate("13/01/26", y, mo, d));
  CHECK(!Lx200::parseDate("12-10-26", y, mo, d));
  CHECK(Lx200::parseUtcOffset("-02", v) && v == -2);
  CHECK(Lx200::parseUtcOffset("+05.5", v) && v == 5.5);
  CHECK(Lx200::parseUtcOffset("-14.0", v) && v == -14);
  CHECK(!Lx200::parseUtcOffset("15", v));
  CHECK(!Lx200::parseUtcOffset("+", v));
}

// ---------------------------------------------------------------- LX200 sessions

TEST("lx200: identification, precision, split and batched commands, unknown commands") {
  sim::SimRunner r(30);
  Lx200 s(r.app);
  CHECK_EQ_STR(lx(s, "\x06"), "A");
  CHECK_EQ_STR(lx(s, ":GVP#"), "Rockerstep#");
  CHECK_EQ_STR(lx(s, ":GVN#"), "0.1.1#");
  CHECK_EQ_STR(lx(s, ":GVF#"), "Rockerstep 0.1.1#");
  std::string date = lx(s, ":GVD#");
  CHECK(date.size() == 12 && date[3] == ' ' && date[6] == ' ' && date.back() == '#');
  std::string tm = lx(s, ":GVT#");
  CHECK(tm.size() == 9 && tm[2] == ':' && tm[5] == ':');
  // Split across packets, several per packet, Stellarium's leading '#'.
  CHECK_EQ_STR(lx(s, ":GV"), "");
  CHECK_EQ_STR(lx(s, "P"), "");
  CHECK_EQ_STR(lx(s, "#"), "Rockerstep#");
  CHECK_EQ_STR(lx(s, "#:GVN#:GT#\r\n:GVP#"), "0.1.1#60.1#Rockerstep#");
  // Precision.
  CHECK(lx(s, ":GR#").size() == 9);   // HH:MM:SS#
  CHECK(lx(s, ":GD#").size() == 10);  // sDD*MM:SS#
  CHECK_EQ_STR(lx(s, ":U#"), "");
  CHECK(lx(s, ":GR#").size() == 8);   // HH:MM.T#
  CHECK(lx(s, ":GD#").size() == 7);   // sDD*MM#
  CHECK_EQ_STR(lx(s, ":P#"), "HIGH PRECISION");
  CHECK_EQ_STR(lx(s, ":P#"), "LOW PRECISION");
  CHECK_EQ_STR(lx(s, ":U#"), "");
  // Target.
  CHECK_EQ_STR(lx(s, ":Sr 05:34:32#"), "1");
  CHECK_EQ_STR(lx(s, ":Sd -05*23:15#"), "1");
  CHECK_EQ_STR(lx(s, ":Gr#:Gd#"), "05:34:32#-05*23:15#");
  CHECK_EQ_STR(lx(s, ":Sr25:00:00#:Sd+95*00:00#"), "00");
  CHECK_EQ_STR(lx(s, ":Gr#"), "05:34:32#");
  CHECK_EQ_STR(lx(s, ":Sa+45*00:00#:Sz120*00:00#"), "11");
  // Unknown commands: no reply, logged.
  CHECK_EQ_STR(lx(s, ":XYZ#:AA#:GVN#"), "0.1.1#");
  CHECK(r.app.logText().find("unknown command :XYZ#") != std::string::npos);
  // Overlong garbage is dropped without breaking the stream.
  CHECK_EQ_STR(lx(s, ":" + std::string(200, 'x') + "#:GVP#"), "Rockerstep#");
  CHECK_EQ_STR(lx(s, ":GW#"), "AN0#");
}

TEST("lx200: date, time and UTC offset combine into UTC; site in Meade conventions") {
  sim::SimRunner r(31);
  setup(r, false);
  Lx200 s(r.app);
  // SkySafari/INDI order: offset, local time, then date (UTC+2: Meade offset -02).
  CHECK_EQ_STR(lx(s, ":SG-02#"), "1");
  CHECK_EQ_STR(lx(s, ":SL22:00:00#"), "1");
  CHECK(!r.app.time().valid());  // no date yet
  std::string reply = lx(s, ":SC12/10/26#");
  CHECK(reply == "1Updating Planetary Data#" + std::string(30, ' ') + "#");
  CHECK(r.app.time().valid());
  CHECK(r.app.time().source() == astro::TimeSource::Lx200);
  CHECK_NEAR(static_cast<double>(r.app.utcNow() - kTestUtc()) / 1e6, 0, 0.01);
  CHECK_EQ_STR(lx(s, ":GG#"), "-02#");
  CHECK_EQ_STR(lx(s, ":GC#"), "12/10/26#");
  CHECK_EQ_STR(lx(s, ":GL#").substr(0, 6), "22:00:");
  CHECK_EQ_STR(lx(s, ":Ga#").substr(0, 6), "10:00:");
  // A half-hour zone (India, UTC+5:30) given as -05.5 moves UTC accordingly.
  CHECK_EQ_STR(lx(s, ":SG-05.5#"), "1");
  CHECK_EQ_STR(lx(s, ":SL01:30:00#"), "1");
  CHECK(lx(s, ":SC12/11/26#")[0] == '1');
  CHECK_NEAR(static_cast<double>(r.app.utcNow() - kTestUtc()) / 1e6, 0, 0.01);  // 2026-12-11 01:30 IST
  CHECK_EQ_STR(lx(s, ":GG#"), "-05.5#");
  CHECK_EQ_STR(lx(s, ":SC13/45/26#"), "0");
  // Site: latitude, and longitude west-positive on the wire.
  CHECK_EQ_STR(lx(s, ":St+44*26#"), "1");
  CHECK_EQ_STR(lx(s, ":Sg333*54#"), "1");
  CHECK_NEAR(r.app.settings().lat, 44 + 26 / 60.0, 1e-9);
  CHECK_NEAR(r.app.settings().lon, 26.1, 1e-9);
  CHECK_EQ_STR(lx(s, ":Gt#:Gg#"), "+44*26#-026*06#");
  CHECK_EQ_STR(lx(s, ":Sg+071*04#"), "1");
  CHECK_NEAR(r.app.settings().lon, -(71 + 4 / 60.0), 1e-9);
  CHECK_EQ_STR(lx(s, ":Sg-026*06#:St-91*00#"), "10");
  CHECK_NEAR(r.app.settings().lon, 26.1, 1e-9);
  // Local time with the phone's zone when the client never sent one.
  Lx200 s2(r.app);
  CHECK_EQ_STR(lx(s2, ":GG#"), "-02#");  // settings tz = +120 min
  // :GS# is the local sidereal time.
  std::string st = lx(s, ":GS#");
  double lstH = astro::lst(r.app.utcNow(), r.app.mount().site()) / kHourAngle, got;
  CHECK(Lx200::parseRa(st.substr(0, 8), got) && std::fabs(got - lstH) < 2.0 / 3600);
}

TEST("lx200: moves, rates, stops, guide pulses and a client that disconnects") {
  sim::SimRunner r(32);
  setup(r);
  Lx200 s(r.app);
  auto state = [&]() { return json::Value::parse(r.app.stateJson())["mount"]; };
  CHECK_EQ_STR(lx(s, ":RC#:Mw#"), "");
  r.run(1.0);
  CHECK_EQ_STR(state()["state"].asStr(), "jogging");
  CHECK_NEAR(state()["axes"].at(0)["rate"].asNum(), 16 * kSiderealRate / kDeg, 1e-4);
  CHECK_NEAR(state()["axes"].at(1)["rate"].asNum(), 0, 1e-9);
  lx(s, ":Qe#");  // moving west, not east: no effect
  r.run(0.5);
  CHECK_EQ_STR(state()["state"].asStr(), "jogging");
  lx(s, ":Qw#");
  r.run(1.0);
  CHECK_EQ_STR(state()["state"].asStr(), "idle");
  // Slew rate up, then reverse, then stop everything.
  lx(s, ":RS#:Mn#");
  r.run(1.0);
  CHECK(state()["axes"].at(1)["rate"].asNum() > 1.0);
  lx(s, ":Ms#");
  r.run(2.5);
  CHECK(state()["axes"].at(1)["rate"].asNum() < -1.0);
  lx(s, ":R5#");  // find speed (1 deg/s) applies to the move in progress
  r.run(2.0);
  CHECK_NEAR(state()["axes"].at(1)["rate"].asNum(), -1.0, 1e-6);
  lx(s, ":Q#");
  r.run(1.5);
  CHECK_EQ_STR(state()["state"].asStr(), "idle");
  // A client that started a move and went away stops it.
  lx(s, ":RM#:Me#");
  r.run(0.5);
  CHECK(s.moving());
  s.disconnected();
  r.run(1.5);
  CHECK_EQ_STR(state()["state"].asStr(), "idle");
  // Guide pulses need tracking.
  align2(r, kCapella, kDeneb);
  CHECK_EQ_STR(lx(s, ":Te#"), "1");
  r.run(1.0);
  CHECK_EQ_STR(lx(s, ":GW#"), "AT2#");
  double dec0 = state()["target"].isNull() ? 0 : 0;
  (void)dec0;
  lx(s, ":Mgn1000#");
  CHECK(r.app.mount().guiding());
  r.run(1.2);
  CHECK(!r.app.mount().guiding());
  CHECK_EQ_STR(lx(s, ":Td#"), "1");
  r.run(0.5);
  CHECK_EQ_STR(lx(s, ":GW#"), "AN2#");
}

TEST("lx200: GoTo errors are reported in Meade's format; park and unpark") {
  sim::SimRunner r(33);
  setup(r, false);
  Lx200 s(r.app);
  lx(s, target(1, 41));
  CHECK_EQ_STR(lx(s, ":MS#"), std::string("2") + motion::errText(motion::Err::NoTime) + "#");
  CHECK_EQ_STR(lx(s, ":SG-02#:SL22:00:00#").substr(0, 2), "11");
  CHECK(lx(s, ":SC12/10/26#")[0] == '1');
  CHECK_EQ_STR(lx(s, ":MS#"), std::string("2") + motion::errText(motion::Err::NotAligned) + "#");
  align2(r, kCapella, kDeneb);
  CHECK_EQ_STR(lx(s, target(12, -80) + ":MS#"), "111Object below horizon#");
  // Park, refuse GoTo while parked, unpark.
  lx(s, ":hP#");
  r.run(1.0);
  CHECK_EQ_STR(lx(s, ":D#"), "\x7F#");
  CHECK(waitState(r, "parked", 120));
  double ra, dec;
  apparent(r, kM31, ra, dec);
  CHECK_EQ_STR(lx(s, target(ra, dec) + ":MS#"), std::string("11") + "2" + motion::errText(motion::Err::Parked) + "#");
  CHECK_EQ_STR(lx(s, ":hR#"), "1");
  CHECK_EQ_STR(lx(s, ":MS#"), "0");
  CHECK_EQ_STR(lx(s, ":D#"), "\x7F#");
  CHECK(waitState(r, "tracking", 120));
  CHECK_EQ_STR(lx(s, ":D#"), "#");
}

TEST("lx200: Stellarium-style session: sync on two stars, then GoTo") {
  sim::SimRunner r(34);
  setup(r);
  Lx200 s(r.app);
  double ra, dec;
  for (const Star* st : {&kCapella, &kDeneb}) {
    pushOnto(r, *st);
    apparent(r, *st, ra, dec);
    CHECK_EQ_STR(lx(s, target(ra, dec)), "11");
    CHECK_EQ_STR(lx(s, ":CM#"), "N/A#");
  }
  CHECK(r.app.mount().pointingModel().points == 2);
  apparent(r, kM31, ra, dec);
  CHECK_EQ_STR(lx(s, "#:Q#" + target(ra, dec) + ":MS#"), "110");
  CHECK(waitState(r, "tracking", 120));
  r.run(5);
  double err = errorTo(r, kM31) / kArcmin;
  std::printf("     Stellarium: GoTo M31 after 2 syncs: %.1f' off\n", err);
  CHECK(err < 40);  // the simulated mount has 0.35 deg of altitude index error (needs 3 stars)
  // The position reported over LX200 agrees with the target (the mount believes it is on it).
  apparent(r, kM31, ra, dec);
  CHECK(lxSeparation(lx(s, ":GR#"), lx(s, ":GD#"), ra, dec) < 1.0);
}

TEST("lx200: SkySafari-style session: site and time from the app, three syncs, GoTo, J2000 option") {
  sim::SimRunner r(35);
  setup(r, false);
  Lx200 s(r.app);
  CHECK_EQ_STR(lx(s, ":St+44*26#:Sg333*54#:SG-02#:SL22:00:00#"), "1111");
  CHECK(lx(s, ":SC12/10/26#")[0] == '1');
  double ra, dec;
  for (const Star* st : {&kCapella, &kDeneb, &kAldebaran}) {
    pushOnto(r, *st);
    apparent(r, *st, ra, dec);
    lx(s, target(ra, dec));
    CHECK_EQ_STR(lx(s, ":CM#"), "N/A#");
  }
  apparent(r, kM45, ra, dec);
  CHECK_EQ_STR(lx(s, target(ra, dec) + ":MS#"), "110");
  CHECK(waitState(r, "tracking", 120));
  r.run(5);
  double err = errorTo(r, kM45) / kArcmin;
  std::printf("     SkySafari: GoTo M45 after 3 syncs: %.1f' off\n", err);
  CHECK(err < 10);
  // Centre it with the arrow buttons, then sync: the scope must stay where it is (and stay on target).
  lx(s, ":RG#:Mn#");
  r.run(2.0);
  lx(s, ":Qn#");
  r.run(1.5);
  CHECK(waitState(r, "tracking", 10));
  pushOnto(r, kM45);
  CHECK(waitState(r, "tracking", 10));
  apparent(r, kM45, ra, dec);
  lx(s, target(ra, dec));
  CHECK_EQ_STR(lx(s, ":CM#"), "N/A#");
  r.run(5);
  double after = errorTo(r, kM45) / kArcmin;
  std::printf("     SkySafari: after centring and sync: %.2f' off\n", after);
  CHECK(after < 1.0);
  // J2000 coordinates on request.
  CHECK(call(r, "settings.set", R"({"proto":{"lx200J2000":true}})").ok);
  CHECK(lxSeparation(lx(s, ":GR#"), lx(s, ":GD#"), kM45.ra / 15, kM45.dec) < 1.0);
}

// ---------------------------------------------------------------- Basic Encoder

TEST("basicenc: Q, H and V replies") {
  sim::SimRunner r(36);
  setup(r);
  proto::BasicEncoder be(r.app);
  std::string out;
  be.feed("Q", 1, out);
  CHECK(out.size() == 14 && out[0] == '+' && out[6] == '\t' && out[7] == '+' && out[13] == '\r');
  motion::MountSnapshot snap = r.app.mount().snapshot();
  char expect[32];
  std::snprintf(expect, sizeof(expect), "+%05d\t+%05d\r", proto::BasicEncoder::toCounts(snap.axes[0].enc, 36000),
                proto::BasicEncoder::toCounts(snap.axes[1].enc, 36000));
  CHECK_EQ_STR(out, expect);
  out.clear();
  be.feed("H", 1, out);
  CHECK_EQ_STR(out, "36000-36000\r\n");
  out.clear();
  be.feed("xV\r\nQQ", 6, out);
  CHECK(out.size() == 11 + 28 && out.substr(0, 11) == "Rockerstep\r");
  CHECK(call(r, "settings.set", R"({"proto":{"encoderCounts":8192}})").ok);
  r.run(1.1);
  out.clear();
  be.feed("H", 1, out);
  CHECK_EQ_STR(out, "08192-08192\r\n");
  CHECK(proto::BasicEncoder::toCounts(-0.0001, 36000) == 35999);
  CHECK(proto::BasicEncoder::toCounts(kTwoPi - 1e-9, 36000) == 0);
  CHECK(proto::BasicEncoder::toCounts(kPi, 36000) == 18000);
  // Moving the scope by hand changes the counts by the right amount.
  int az0 = proto::BasicEncoder::toCounts(r.app.mount().snapshot().axes[0].enc, 8192);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = 2 * kDeg;
  }
  r.run(5.0);
  {
    std::lock_guard<std::mutex> lk(r.hal.worldMutex());
    r.world.push[0] = 0;
  }
  r.run(0.5);
  int az1 = proto::BasicEncoder::toCounts(r.app.mount().snapshot().axes[0].enc, 8192);
  CHECK_NEAR((az1 - az0 + 8192) % 8192, 10.0 / 360 * 8192, 3);
}

// ---------------------------------------------------------------- Alpaca

namespace {
struct AlpacaClient {
  proto::Alpaca a;
  uint32_t txn = 100;
  explicit AlpacaClient(app::App& app) : a(app, 80, 11111) {}
  proto::AlpacaResponse raw(const std::string& method, const std::string& path, const std::string& query,
                            const std::string& body = "") {
    proto::AlpacaRequest q;
    q.method = method;
    q.path = path;
    q.query = query;
    q.body = body;
    q.host = "192.168.4.1";
    return a.handle(q);
  }
  json::Value get(const std::string& member, const std::string& query = "") {
    std::string q = "ClientID=1&ClientTransactionID=" + std::to_string(++txn) + (query.empty() ? "" : "&" + query);
    proto::AlpacaResponse r = raw("GET", "/api/v1/telescope/0/" + member, q);
    json::Value v = json::Value::parse(r.body);
    if (r.status != 200) v.set("http", r.status);
    return v;
  }
  json::Value put(const std::string& member, const std::string& body = "") {
    std::string b = "ClientID=1&ClientTransactionID=" + std::to_string(++txn) + (body.empty() ? "" : "&" + body);
    proto::AlpacaResponse r = raw("PUT", "/api/v1/telescope/0/" + member, "", b);
    json::Value v = r.status == 200 ? json::Value::parse(r.body) : json::Value::object();
    if (r.status != 200) v.set("http", r.status);
    return v;
  }
  int err(const json::Value& v) { return v["ErrorNumber"].asInt(); }
  bool waitNotSlewing(sim::SimRunner& r, double maxS) {
    for (double t = 0; t < maxS; t += 0.25) {
      if (!get("slewing")["Value"].asBool(true)) return true;
      r.run(0.25);
    }
    return false;
  }
};
}  // namespace

TEST("alpaca: protocol rules, management API, discovery and the setup page") {
  sim::SimRunner r(40);
  AlpacaClient c(r.app);
  json::Value v = c.get("name");
  CHECK_EQ_STR(v["Value"].asStr(), "Rockerstep Telescope");
  CHECK(v["ClientTransactionID"].asInt() == 101);
  CHECK(v["ServerTransactionID"].asInt() >= 1);
  CHECK(v["ErrorNumber"].asInt() == 0 && v["ErrorMessage"].asStr().empty());
  int s1 = v["ServerTransactionID"].asInt();
  CHECK(c.get("interfaceversion")["ServerTransactionID"].asInt() == s1 + 1);
  CHECK(c.get("interfaceversion")["Value"].asInt() == 3);
  // GET parameter names are case-insensitive; PUT form names are case-sensitive.
  auto r1 = c.raw("GET", "/api/v1/telescope/0/name", "clientid=1&clienttransactionid=55");
  CHECK(json::Value::parse(r1.body)["ClientTransactionID"].asInt() == 55);
  auto r2 = c.raw("PUT", "/api/v1/telescope/0/connected", "", "ClientID=1&clienttransactionid=56&Connected=true");
  CHECK(r2.status == 200 && json::Value::parse(r2.body)["ClientTransactionID"].asInt() == 0);
  auto r3 = c.raw("PUT", "/api/v1/telescope/0/connected", "", "ClientID=1&ClientTransactionID=57&connected=true");
  CHECK(r3.status == 400 && r3.contentType.find("text/plain") == 0);
  auto r4 = c.raw("PUT", "/api/v1/telescope/0/connected", "", "Connected=maybe");
  CHECK(r4.status == 400);
  auto r5 = c.raw("GET", "/api/v1/telescope/0/name", "ClientTransactionID=-5");
  CHECK(r5.status == 200 && json::Value::parse(r5.body)["ClientTransactionID"].asInt() == 0);
  // URLs.
  CHECK(c.raw("GET", "/api/v1/Telescope/0/name", "").status == 404);
  CHECK(c.raw("GET", "/api/v1/camera/0/name", "").status == 404);
  CHECK(c.raw("GET", "/api/v1/telescope/1/name", "").status == 404);
  CHECK(c.raw("GET", "/api/v1/telescope/0/descrip", "").status == 404);
  CHECK(c.raw("POST", "/api/v1/telescope/0/connected", "", "Connected=true").status == 405);
  CHECK(c.raw("GET", "/api/v1/telescope/0/abortslew", "").status == 405);
  CHECK(c.raw("PUT", "/api/v1/telescope/0/altitude", "", "").status == 405);
  // Management.
  json::Value m = json::Value::parse(c.raw("GET", "/management/apiversions", "ClientTransactionID=3").body);
  CHECK(m["Value"].size() == 1 && m["Value"].at(0).asInt() == 1 && m["ClientTransactionID"].asInt() == 3);
  m = json::Value::parse(c.raw("GET", "/management/v1/configureddevices", "").body);
  CHECK_EQ_STR(m["Value"].at(0)["DeviceType"].asStr(), "Telescope");
  CHECK(m["Value"].at(0)["DeviceNumber"].asInt() == 0);
  CHECK(!m["Value"].at(0)["UniqueID"].asStr().empty());
  m = json::Value::parse(c.raw("GET", "/management/v1/description", "").body);
  CHECK_EQ_STR(m["Value"]["ManufacturerVersion"].asStr(), "0.1.1");
  // Discovery and the setup page.
  CHECK(proto::Alpaca::isDiscoveryRequest("alpacadiscovery1", 16));
  CHECK(!proto::Alpaca::isDiscoveryRequest("alpacadiscovery", 15));
  CHECK_EQ_STR(proto::Alpaca::discoveryReply(11111), "{\"AlpacaPort\":11111}");
  auto page = c.raw("GET", "/setup/v1/telescope/0/setup", "");
  CHECK(page.contentType.find("text/html") == 0 && page.body.find("http://192.168.4.1/") != std::string::npos);
  // Capabilities.
  CHECK(c.get("alignmentmode")["Value"].asInt() == 0);
  CHECK(c.get("equatorialsystem")["Value"].asInt() == 1);
  CHECK(c.get("canslewasync")["Value"].asBool() && !c.get("canslew")["Value"].asBool(true));
  CHECK(c.get("canslewaltazasync")["Value"].asBool() && !c.get("canslewaltaz")["Value"].asBool(true));
  CHECK(c.get("cansync")["Value"].asBool() && !c.get("cansyncaltaz")["Value"].asBool(true));
  CHECK(c.get("canpark")["Value"].asBool() && c.get("canunpark")["Value"].asBool());
  CHECK(!c.get("cansetpark")["Value"].asBool(true) && !c.get("canfindhome")["Value"].asBool(true));
  CHECK(c.get("canpulseguide")["Value"].asBool() && c.get("cansettracking")["Value"].asBool());
  CHECK(c.get("doesrefraction")["Value"].asBool());
  CHECK(c.get("canmoveaxis", "Axis=0")["Value"].asBool() && c.get("canmoveaxis", "Axis=1")["Value"].asBool());
  CHECK(!c.get("canmoveaxis", "Axis=2")["Value"].asBool(true));
  CHECK(c.err(c.get("canmoveaxis", "Axis=3")) == proto::ascom::kInvalidValue);
  CHECK(c.get("canmoveaxis", "Axis=x")["http"].asInt() == 400);
  CHECK(c.get("canmoveaxis")["http"].asInt() == 400);
  json::Value rates = c.get("axisrates", "Axis=0")["Value"];
  CHECK(rates.size() == 1 && rates.at(0)["Minimum"].asNum() == 0 && rates.at(0)["Maximum"].asNum() == 10);
  CHECK(c.get("axisrates", "Axis=2")["Value"].size() == 0);
  CHECK(c.get("trackingrates")["Value"].size() == 3);
  CHECK_NEAR(c.get("aperturediameter")["Value"].asNum(), 0.406, 1e-9);
  CHECK_NEAR(c.get("focallength")["Value"].asNum(), 1.829, 1e-9);
  CHECK_NEAR(c.get("aperturearea")["Value"].asNum(), kPi * 0.203 * 0.203, 1e-9);
  CHECK(!c.get("athome")["Value"].asBool(true));
  CHECK(c.err(c.get("sideofpier")) == proto::ascom::kNotImplemented);
  CHECK(c.err(c.get("destinationsideofpier", "RightAscension=1&Declination=2")) == proto::ascom::kNotImplemented);
  CHECK(c.get("destinationsideofpier", "RightAscension=1")["http"].asInt() == 400);
  CHECK(c.err(c.put("doesrefraction", "DoesRefraction=false")) == proto::ascom::kNotImplemented);
  CHECK(c.put("doesrefraction", "DoesRefraction=nah")["http"].asInt() == 400);
  CHECK(c.get("rightascensionrate")["Value"].asNum() == 0);
  CHECK(c.err(c.put("rightascensionrate", "RightAscensionRate=0")) == proto::ascom::kNotImplemented);
  CHECK(c.get("guideratedeclination")["Value"].asNum() > 0.002);
  CHECK(c.err(c.put("action", "Action=x&Parameters=")) == proto::ascom::kActionNotImplemented);
  CHECK(c.err(c.put("commandblind", "Command=:Q#&Raw=true")) == proto::ascom::kNotImplemented);
  CHECK(c.get("supportedactions")["Value"].isArray());
}

TEST("alpaca: time, site, target and settle-time properties") {
  sim::SimRunner r(41);
  setup(r, false);
  AlpacaClient c(r.app);
  // UTCDate sets the time when nothing better is known; ISO 8601 with 7 decimals.
  CHECK(c.put("utcdate", "UTCDate=2026-12-10T20:00:00.5000000Z")["ErrorNumber"].asInt() == 0);
  CHECK(r.app.time().valid() && r.app.time().source() == astro::TimeSource::Alpaca);
  std::string u = c.get("utcdate")["Value"].asStr();
  CHECK(u.size() == 28 && u.substr(0, 20) == "2026-12-10T20:00:00." && u.back() == 'Z');
  int64_t back;
  CHECK(proto::Alpaca::parseUtc(u, back) && std::llabs(back - (kTestUtc() + 500000)) < 20000);
  CHECK(proto::Alpaca::parseUtc("2026-12-10T22:00:00+02:00", back) && back == kTestUtc());
  CHECK(!proto::Alpaca::parseUtc("2026-13-10T22:00:00Z", back));
  CHECK(!proto::Alpaca::parseUtc("yesterday", back));
  CHECK(c.put("utcdate", "UTCDate=not-a-date")["http"].asInt() == 400);
  CHECK_EQ_STR(proto::Alpaca::formatUtc(kTestUtc() + 1234567), "2026-12-10T20:00:01.2345670Z");
  double lst = astro::lst(r.app.utcNow(), r.app.mount().site()) / kHourAngle;
  CHECK_NEAR(c.get("siderealtime")["Value"].asNum(), lst, 1e-4);
  // Site.
  CHECK_NEAR(c.get("sitelatitude")["Value"].asNum(), 44.43, 1e-9);
  CHECK(c.err(c.put("sitelatitude", "SiteLatitude=91")) == proto::ascom::kInvalidValue);
  CHECK(c.err(c.put("sitelongitude", "SiteLongitude=-181")) == proto::ascom::kInvalidValue);
  CHECK(c.err(c.put("siteelevation", "SiteElevation=10001")) == proto::ascom::kInvalidValue);
  CHECK(c.put("siteelevation", "SiteElevation=512.5")["ErrorNumber"].asInt() == 0);
  CHECK(c.put("sitelongitude", "SiteLongitude=25.5")["ErrorNumber"].asInt() == 0);
  CHECK_NEAR(r.app.settings().elev, 512.5, 1e-9);
  CHECK_NEAR(c.get("sitelongitude")["Value"].asNum(), 25.5, 1e-9);
  CHECK_NEAR(c.get("sitelatitude")["Value"].asNum(), 44.43, 1e-9);
  // Target.
  CHECK(c.err(c.get("targetrightascension")) == proto::ascom::kValueNotSet);
  CHECK(c.err(c.get("targetdeclination")) == proto::ascom::kValueNotSet);
  CHECK(c.err(c.put("targetrightascension", "TargetRightAscension=24")) == proto::ascom::kInvalidValue);
  CHECK(c.err(c.put("targetdeclination", "TargetDeclination=-90.5")) == proto::ascom::kInvalidValue);
  CHECK(c.put("targetrightascension", "TargetRightAscension=5.5")["ErrorNumber"].asInt() == 0);
  CHECK_NEAR(c.get("targetrightascension")["Value"].asNum(), 5.5, 1e-12);
  CHECK(c.put("targetrightascension", "TargetRightAscension=abc")["http"].asInt() == 400);
  CHECK(c.put("targetrightascension", "targetrightascension=5")["http"].asInt() == 400);
  // A client connecting starts a new session without a target.
  CHECK(c.put("connected", "Connected=true")["ErrorNumber"].asInt() == 0);
  CHECK(c.err(c.get("targetrightascension")) == proto::ascom::kValueNotSet);
  CHECK(c.put("targetrightascension", "TargetRightAscension=5.5")["ErrorNumber"].asInt() == 0);
  CHECK(c.put("connected", "Connected=true")["ErrorNumber"].asInt() == 0);  // already connected: kept
  CHECK_NEAR(c.get("targetrightascension")["Value"].asNum(), 5.5, 1e-12);
  // Settle time.
  CHECK(c.get("slewsettletime")["Value"].asInt() == 0);
  CHECK(c.err(c.put("slewsettletime", "SlewSettleTime=-1")) == proto::ascom::kInvalidValue);
  CHECK(c.put("slewsettletime", "SlewSettleTime=1.5")["http"].asInt() == 400);
  CHECK(c.put("slewsettletime", "SlewSettleTime=2")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("slewsettletime")["Value"].asInt() == 2);
}

TEST("alpaca: slews, tracking, sync, alt/az slew, MoveAxis, pulse guiding, park, errors") {
  sim::SimRunner r(42);
  setup(r);
  AlpacaClient c(r.app);
  double ra, dec;
  apparent(r, kM31, ra, dec);
  char buf[160];
  std::snprintf(buf, sizeof(buf), "RightAscension=%.8f&Declination=%.8f", ra, dec);
  const std::string m31 = buf;
  // Not connected: motion is refused.
  CHECK(c.err(c.put("slewtocoordinatesasync", m31)) == proto::ascom::kNotConnected);
  CHECK(c.err(c.put("tracking", "Tracking=true")) == proto::ascom::kNotConnected);
  CHECK(c.put("connected", "Connected=true")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("connected")["Value"].asBool());
  // Not aligned yet.
  CHECK(c.err(c.put("tracking", "Tracking=true")) == proto::ascom::kInvalidOperation);
  align2(r, kCapella, kDeneb);
  // Tracking reads back at once.
  CHECK(c.put("tracking", "Tracking=true")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("tracking")["Value"].asBool());
  CHECK(c.put("trackingrate", "TrackingRate=1")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("trackingrate")["Value"].asInt() == 1);
  CHECK(c.err(c.put("trackingrate", "TrackingRate=3")) == proto::ascom::kInvalidValue);
  CHECK(c.put("trackingrate", "TrackingRate=0")["ErrorNumber"].asInt() == 0);
  // Bad coordinates.
  CHECK(c.err(c.put("slewtocoordinatesasync", "RightAscension=25&Declination=10")) == proto::ascom::kInvalidValue);
  CHECK(c.err(c.put("slewtocoordinatesasync", "RightAscension=1&Declination=-100")) == proto::ascom::kInvalidValue);
  CHECK(c.put("slewtocoordinatesasync", "RightAscension=1")["http"].asInt() == 400);
  CHECK(c.err(c.put("slewtocoordinates", m31)) == proto::ascom::kNotImplemented);
  // Below the horizon.
  CHECK(c.err(c.put("slewtocoordinatesasync", "RightAscension=12&Declination=-80")) == proto::ascom::kInvalidValue);
  // The slew: Slewing at once, then settles on the target.
  CHECK(c.put("slewtocoordinatesasync", m31)["ErrorNumber"].asInt() == 0);
  CHECK(c.get("slewing")["Value"].asBool());
  CHECK_NEAR(c.get("targetrightascension")["Value"].asNum(), ra, 1e-7);  // sent with 8 decimals
  CHECK(c.waitNotSlewing(r, 120));
  double dRa = std::fabs(c.get("rightascension")["Value"].asNum() - ra) * 15 * 3600 * std::cos(dec * kDeg);
  double dDec = std::fabs(c.get("declination")["Value"].asNum() - dec) * 3600;
  std::printf("     Alpaca slew: reported position %.1f\" / %.1f\" from the target, true error %.1f'\n", dRa, dDec,
              errorTo(r, kM31) / kArcmin);
  CHECK(dRa < 10 && dDec < 10);
  CHECK(errorTo(r, kM31) < 40 * kArcmin);
  // The reported position stays on the target while tracking.
  r.run(30);
  CHECK(std::fabs(c.get("rightascension")["Value"].asNum() - ra) * 15 * 3600 < 10);
  // Pulse guiding: north moves the declination by the guide rate times the duration; east moves the
  // right ascension coordinate by GuideRateRightAscension times the duration.
  double rateDec = c.get("guideratedeclination")["Value"].asNum();
  double rateRa = c.get("guideraterightascension")["Value"].asNum();
  double dec0 = c.get("declination")["Value"].asNum(), ra0 = c.get("rightascension")["Value"].asNum();
  CHECK(c.put("pulseguide", "Direction=0&Duration=2000")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("ispulseguiding")["Value"].asBool());
  for (int i = 0; i < 40 && c.get("ispulseguiding")["Value"].asBool(); i++) r.run(0.1);
  CHECK(!c.get("ispulseguiding")["Value"].asBool(true));
  double dDecGuide = (c.get("declination")["Value"].asNum() - dec0) * 3600;
  double dRaGuide = (c.get("rightascension")["Value"].asNum() - ra0) * 15 * 3600;
  std::printf("     pulse north 2 s: dDec %.2f\" (expected %.2f\"), dRA %.2f\"\n", dDecGuide, rateDec * 2 * 3600,
              dRaGuide);
  CHECK_NEAR(dDecGuide, rateDec * 2 * 3600, 1.0);
  CHECK(std::fabs(dRaGuide) < 1.0);
  dec0 = c.get("declination")["Value"].asNum();
  ra0 = c.get("rightascension")["Value"].asNum();
  CHECK(c.put("pulseguide", "Direction=2&Duration=3000")["ErrorNumber"].asInt() == 0);
  for (int i = 0; i < 50 && c.get("ispulseguiding")["Value"].asBool(); i++) r.run(0.1);
  dRaGuide = (c.get("rightascension")["Value"].asNum() - ra0) * 15 * 3600;
  dDecGuide = (c.get("declination")["Value"].asNum() - dec0) * 3600;
  std::printf("     pulse east 3 s: dRA %.2f\" (expected %.2f\"), dDec %.2f\"\n", dRaGuide, rateRa * 3 * 3600,
              dDecGuide);
  CHECK_NEAR(dRaGuide, rateRa * 3 * 3600, 1.0);
  CHECK(std::fabs(dDecGuide) < 1.0);
  CHECK(c.err(c.put("pulseguide", "Direction=4&Duration=10")) == proto::ascom::kInvalidValue);
  CHECK(c.put("pulseguide", "Direction=0")["http"].asInt() == 400);
  // Sync on the target: accepted, sets the target, the scope stays put.
  double errBefore = errorTo(r, kM31);
  CHECK(c.put("synctocoordinates", m31)["ErrorNumber"].asInt() == 0);
  r.run(5);
  CHECK(std::fabs(errorTo(r, kM31) - errBefore) < 2 * kArcmin);
  // Alt/az slews need tracking off; RA/Dec slews need it on.
  CHECK(c.err(c.put("slewtoaltazasync", "Azimuth=120&Altitude=50")) == proto::ascom::kInvalidOperation);
  CHECK(c.put("tracking", "Tracking=false")["ErrorNumber"].asInt() == 0);
  CHECK(!c.get("tracking")["Value"].asBool(true));
  CHECK(c.err(c.put("slewtocoordinatesasync", m31)) == proto::ascom::kInvalidOperation);
  CHECK(c.err(c.put("slewtoaltazasync", "Azimuth=400&Altitude=50")) == proto::ascom::kInvalidValue);
  CHECK(c.put("slewtoaltazasync", "Azimuth=120&Altitude=50")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("slewing")["Value"].asBool());
  CHECK(c.waitNotSlewing(r, 120));
  double dAz = std::fabs(c.get("azimuth")["Value"].asNum() - 120) * 60 * std::cos(50 * kDeg);
  double dAlt = std::fabs(c.get("altitude")["Value"].asNum() - 50) * 60;
  std::printf("     Alpaca alt/az slew: %.2f' / %.2f' from the requested position\n", dAz, dAlt);
  CHECK(dAz < 2.5 && dAlt < 2.5);
  // MoveAxis.
  CHECK(c.err(c.put("moveaxis", "Axis=0&Rate=11")) == proto::ascom::kInvalidValue);
  CHECK(c.err(c.put("moveaxis", "Axis=2&Rate=1")) == proto::ascom::kInvalidValue);
  CHECK(c.put("moveaxis", "Axis=0")["http"].asInt() == 400);
  double az0 = c.get("azimuth")["Value"].asNum();
  CHECK(c.put("moveaxis", "Axis=0&Rate=2")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("slewing")["Value"].asBool());
  r.run(3.0);
  CHECK(c.get("azimuth")["Value"].asNum() > az0 + 3);
  CHECK(c.put("moveaxis", "Axis=0&Rate=0")["ErrorNumber"].asInt() == 0);
  CHECK(c.waitNotSlewing(r, 10));
  double az1 = c.get("azimuth")["Value"].asNum();
  r.run(2.0);
  CHECK_NEAR(c.get("azimuth")["Value"].asNum(), az1, 0.01);
  // Abort a slew: it stops, tracking returns to what it was.
  CHECK(c.put("tracking", "Tracking=true")["ErrorNumber"].asInt() == 0);
  apparent(r, kM45, ra, dec);
  std::snprintf(buf, sizeof(buf), "RightAscension=%.8f&Declination=%.8f", ra, dec);
  CHECK(c.put("slewtocoordinatesasync", buf)["ErrorNumber"].asInt() == 0);
  r.run(1.0);
  CHECK(c.put("abortslew")["ErrorNumber"].asInt() == 0);
  CHECK(c.waitNotSlewing(r, 10));
  CHECK(c.get("tracking")["Value"].asBool());
  // Target methods.
  CHECK(c.put("targetrightascension", "TargetRightAscension=" + std::to_string(ra))["ErrorNumber"].asInt() == 0);
  CHECK(c.put("targetdeclination", "TargetDeclination=" + std::to_string(dec))["ErrorNumber"].asInt() == 0);
  CHECK(c.put("slewtotargetasync")["ErrorNumber"].asInt() == 0);
  CHECK(c.waitNotSlewing(r, 120));
  CHECK(errorTo(r, kM45) < 40 * kArcmin);
  CHECK(c.put("synctotarget")["ErrorNumber"].asInt() == 0);
  CHECK(c.err(c.put("synctoaltaz", "Azimuth=1&Altitude=2")) == proto::ascom::kNotImplemented);
  // Park: everything that moves is refused while parked.
  CHECK(c.put("park")["ErrorNumber"].asInt() == 0);
  CHECK(c.get("slewing")["Value"].asBool());
  CHECK(c.waitNotSlewing(r, 120));
  CHECK(c.get("atpark")["Value"].asBool());
  CHECK(!c.get("tracking")["Value"].asBool(true));
  CHECK(c.err(c.put("slewtocoordinatesasync", buf)) == proto::ascom::kInvalidWhileParked);
  CHECK(c.err(c.put("synctocoordinates", buf)) == proto::ascom::kInvalidWhileParked);
  CHECK(c.err(c.put("tracking", "Tracking=true")) == proto::ascom::kInvalidWhileParked);
  CHECK(c.put("tracking", "Tracking=false")["ErrorNumber"].asInt() == 0);
  CHECK(c.err(c.put("moveaxis", "Axis=1&Rate=1")) == proto::ascom::kInvalidWhileParked);
  CHECK(c.err(c.put("pulseguide", "Direction=0&Duration=100")) == proto::ascom::kInvalidWhileParked);
  CHECK(c.err(c.put("abortslew")) == proto::ascom::kInvalidWhileParked);
  CHECK(c.err(c.put("setpark")) == proto::ascom::kNotImplemented);
  CHECK(c.err(c.put("findhome")) == proto::ascom::kNotImplemented);
  CHECK(c.put("park")["ErrorNumber"].asInt() == 0);  // parking again is fine
  CHECK(c.put("unpark")["ErrorNumber"].asInt() == 0);
  CHECK(!c.get("atpark")["Value"].asBool(true));
  CHECK(c.put("connected", "Connected=false")["ErrorNumber"].asInt() == 0);
  CHECK(c.err(c.put("park")) == proto::ascom::kNotConnected);
}
