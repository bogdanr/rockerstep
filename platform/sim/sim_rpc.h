// Simulator-only RPC methods (sim.*) and the simulated "hand" that pushes the scope around for them.
// Used by the simulator binary and by the firmware's QEMU variant: no Linux-only APIs here.
//
//   sim.state  {ra?, dec?}      true axis angles, optical axis (az/alt, J2000 RA/Dec), drives, sensors;
//                               with ra/dec (J2000 degrees) also the true pointing error to that object
//   sim.pushTo {ra, dec}        pushes the scope by hand onto a J2000 position (~5 deg/s), then lets go
//   sim.push   {az, alt, ms}    pushes with these rates (deg/s) for ms milliseconds
//   sim.set    {mirrorC, airC, humidity, batteryV, engaged:[b,b], encPresent:[b,b]}
//   sim.leds                    current LED frame as red levels (64 matrix LEDs, then the tray LEDs)
#pragma once
#include <cstdint>
#include <mutex>
#include <string>

#include "app/app.h"
#include "sim_hal.h"
#include "sim_world.h"

namespace dob::sim {

class SimControl {
 public:
  SimControl(SimHal& hal, SimWorld& world, app::App& app);

  // For ServerConfig::rpcHook. Thread-safe (takes hal.worldMutex() for world access).
  bool rpc(const std::string& method, const json::Value& args, app::RpcResult& out);
  // Call from the motion thread right before hal.advance(dt): applies push rates / pushTo goals.
  void tick(double dt);
  // True while a push or pushTo is in progress.
  bool busy() const;

 private:
  enum class Goal : uint8_t { None, Push, PushTo };
  json::Value state(const json::Value& args);

  SimHal& hal_;
  SimWorld& world_;
  app::App& app_;
  mutable std::mutex mu_;  // the goal below (the world itself is guarded by hal.worldMutex())
  Goal goal_ = Goal::None;
  double pushRate_[2] = {0, 0};  // rad/s
  double pushLeftS_ = 0;
  double raJ_ = 0, decJ_ = 0;    // pushTo goal (rad)
  double pushToS_ = 0;           // time spent on the pushTo goal
};

}  // namespace dob::sim
