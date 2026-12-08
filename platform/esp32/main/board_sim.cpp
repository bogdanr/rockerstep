// QEMU build: the board is the simulated telescope from platform/sim (same physics as the Linux
// simulator), so the real firmware image can be tested end to end without hardware.
#include <memory>

#include "board.h"
#include "sim_hal.h"
#include "sim_rpc.h"
#include "sim_world.h"

namespace dob::esp32 {
namespace {

class SimBoard : public Board {
 public:
  SimBoard() : world_(1), hal_(world_) {}
  bool begin(std::string&) override { return true; }
  void attach(app::App& app) override { ctl_ = std::make_unique<sim::SimControl>(hal_, world_, app); }

  void stepperSetRate(int ch, double r) override { hal_.stepperSetRate(ch, r); }
  int64_t stepperPosition(int ch) override { return hal_.stepperPosition(ch); }
  void motorsEnable(bool on) override { hal_.motorsEnable(on); }
  void tmcWrite(const uint8_t* d, int len) override { hal_.tmcWrite(d, len); }
  bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) override {
    return hal_.encoderTransfer(idx, tx, rx, len);
  }
  int switchInput(int idx) override { return hal_.switchInput(idx); }
  float adcVolts(int ch) override { return hal_.adcVolts(ch); }
  int am2302Read(uint8_t* levels, uint16_t* durUs, int max) override { return hal_.am2302Read(levels, durUs, max); }
  void pwmSet(int ch, float duty) override { hal_.pwmSet(ch, duty); }
  void pwmFrequency(int ch, float hz) override { hal_.pwmFrequency(ch, hz); }
  void ledsShow(const uint8_t* grb, int count) override { hal_.ledsShow(grb, count); }

  void motionHook(double dt) override {
    if (ctl_) ctl_->tick(dt);
    hal_.advance(dt);
  }
  bool rpc(const std::string& method, const json::Value& args, app::RpcResult& out) override {
    return ctl_ && ctl_->rpc(method, args, out);
  }
  bool simulated() const override { return true; }

 private:
  sim::SimWorld world_;
  sim::SimHal hal_;
  std::unique_ptr<sim::SimControl> ctl_;
};

}  // namespace

void earlyPinInit() {}

Board* makeBoard() {
  static SimBoard board;
  return &board;
}

}  // namespace dob::esp32
