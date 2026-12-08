// The hardware half of app::Hal: motor drivers, encoders, sensors and outputs.
//   board_e4.cpp  - the FYSETC E4 board (pin map in PLAN.md section 3)
//   board_sim.cpp - QEMU build: the simulated telescope from platform/sim
#pragma once
#include <cstdint>
#include <string>

#include "app/app.h"

namespace dob::esp32 {

class Board {
 public:
  virtual ~Board() = default;
  // Called once from a task pinned to core 1, so the step-timer and LED interrupts live on core 1,
  // away from the WiFi interrupts on core 0. Returns false (and a message) if a device failed to
  // start; the rest of the firmware still runs so the web interface can show the problem.
  virtual bool begin(std::string& err) = 0;
  // Called after the App exists (the simulated board needs it for its RPC methods).
  virtual void attach(app::App& app) { (void)app; }

  virtual void stepperSetRate(int ch, double stepsPerSec) = 0;
  virtual int64_t stepperPosition(int ch) = 0;
  virtual void motorsEnable(bool on) = 0;
  virtual void tmcWrite(const uint8_t* datagram, int len) = 0;
  virtual bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) = 0;
  virtual int switchInput(int idx) = 0;
  virtual float adcVolts(int ch) = 0;
  virtual int am2302Read(uint8_t* levels, uint16_t* durUs, int max) = 0;
  virtual void pwmSet(int ch, float duty) = 0;
  virtual void pwmFrequency(int ch, float hz) = 0;
  virtual void ledsShow(const uint8_t* grb, int count) = 0;

  // Motion task, right before App::motionTick. The simulated board moves its physics here.
  virtual void motionHook(double dt) { (void)dt; }
  // Extra RPC methods (simulator controls). Returns true if handled.
  virtual bool rpc(const std::string& method, const json::Value& args, app::RpcResult& out) {
    (void)method;
    (void)args;
    (void)out;
    return false;
  }
  virtual bool simulated() const { return false; }
};

// Puts every output in its safe state (motors disabled, fan and heater off, no step pulses).
// Call first thing in app_main.
void earlyPinInit();

Board* makeBoard();

}  // namespace dob::esp32
