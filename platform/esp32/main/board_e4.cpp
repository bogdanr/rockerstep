// FYSETC E4 board: step generation, encoder SPI, TMC2209 UART, sensors, fan/heater PWM, WS2812 LEDs.
// Pin map: PLAN.md section 3.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "board.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/ledc.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_tx.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

namespace dob::esp32 {
namespace {

const char* TAG = "board";

// ---------------------------------------------------------------- pins
constexpr gpio_num_t kStepPin[4] = {GPIO_NUM_27, GPIO_NUM_33, GPIO_NUM_14, GPIO_NUM_16};  // X, Y, Z, E0
constexpr gpio_num_t kDirPin[4] = {GPIO_NUM_26, GPIO_NUM_32, GPIO_NUM_12, GPIO_NUM_17};
constexpr gpio_num_t kEnablePin = GPIO_NUM_25;  // shared, low = drivers on
constexpr gpio_num_t kTmcTxPin = GPIO_NUM_15;   // wire from Z-MIN to the drivers' UART line
constexpr gpio_num_t kSpiSck = GPIO_NUM_18, kSpiMiso = GPIO_NUM_19, kSpiMosi = GPIO_NUM_23;  // micro-SD slot
constexpr gpio_num_t kEncCsPin[2] = {GPIO_NUM_5, GPIO_NUM_21};
constexpr gpio_num_t kAirPin = GPIO_NUM_22;      // AM2302 data
constexpr gpio_num_t kLedPin = GPIO_NUM_13;      // fan output P2 -> WS2812 chain (inverted by the transistor)
constexpr gpio_num_t kFanPin = GPIO_NUM_4;       // HEAT_BED output
constexpr gpio_num_t kHeaterPin = GPIO_NUM_2;    // HEAT_E0 output
constexpr gpio_num_t kSwitchPin[2] = {GPIO_NUM_34, GPIO_NUM_35};  // X-MIN, Y-MIN
constexpr adc_channel_t kAdcChannel[2] = {ADC_CHANNEL_0 /* GPIO36, TE */, ADC_CHANNEL_3 /* GPIO39, TB */};
constexpr uart_port_t kTmcUart = UART_NUM_1;

// ---------------------------------------------------------------- step generation
// One GPTimer per axis counting microseconds. The alarm ISR toggles the step pin (the TMC2209 steps on
// both edges) and schedules the next alarm at an absolute time, so the average rate is exact and
// interrupt latency does not accumulate. The motion task only writes `cmd`. When the axis is stopped or
// slow, the ISR still wakes every 2 ms so a new rate takes effect quickly.
// The ISR and everything it touches live in IRAM/DRAM: it keeps running while the flash is busy
// (settings saves, firmware updates).
constexpr int kQ = 7;                   // interval fixed point: 1/128 us
constexpr uint64_t kIdleCheckUs = 2000;
// The motion task sets the rate every 2 ms. If it falls silent for this long (hung, starved), the ISR
// stops the motor by itself. Flash writes pause the task for ~50 ms at most.
constexpr uint64_t kStaleUs = 500000;
constexpr double kMaxStepRate = 40000;  // steps/s (25 us between steps)
constexpr double kMinStepRate = 0.1;    // below: stopped

struct StepChannel {
  uint32_t stepMask = 0, dirMask = 0;
  volatile uint32_t* stepSet = nullptr;  // GPIO set/clear registers
  volatile uint32_t* stepClr = nullptr;
  volatile uint32_t* dirSet = nullptr;
  volatile uint32_t* dirClr = nullptr;
  volatile int32_t cmd = 0;   // signed step interval in 1/128 us; 0 = stopped
  volatile uint32_t seq = 0;  // incremented by every stepperSetRate
  volatile int32_t pos = 0;   // steps, wraps; widened to 64 bits by the reader
  uint32_t seenSeq = 0;       // ISR: last seq seen and when the command goes stale
  uint64_t freshUntil = 0;
  uint64_t lastQ = 0;         // time of the last step, 1/128 us
  int32_t dirOut = 0;         // direction on the DIR pin (+1 / -1), 0 = not set yet
  uint32_t level = 0;         // step pin level
  gptimer_handle_t timer = nullptr;
  // Reader side (motion task only).
  int32_t lastRaw = 0;
  int64_t base = 0;
};

DRAM_ATTR StepChannel gStep[2];
portMUX_TYPE gPosMux = portMUX_INITIALIZER_UNLOCKED;

bool IRAM_ATTR stepAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t* ed, void* arg) {
  StepChannel* c = static_cast<StepChannel*>(arg);
  const uint64_t now = ed->alarm_value;
  const uint64_t nowQ = now << kQ;
  int32_t cmd = c->cmd;
  const uint32_t seq = c->seq;
  if (seq != c->seenSeq) {
    c->seenSeq = seq;
    c->freshUntil = now + kStaleUs;
  } else if (now > c->freshUntil) {
    cmd = 0;  // no new rate for 0.5 s: the motion loop is not running, stop the motor
  }
  uint64_t next;
  if (cmd == 0) {
    c->lastQ = nowQ;
    next = now + kIdleCheckUs;
  } else {
    const int32_t dir = cmd > 0 ? 1 : -1;
    const uint64_t iv = static_cast<uint64_t>(cmd > 0 ? cmd : -cmd);
    if (dir != c->dirOut) {
      // Direction first; the step follows 2 us later (the TMC2209 needs 20 ns of DIR setup time).
      *(dir > 0 ? c->dirSet : c->dirClr) = c->dirMask;
      c->dirOut = dir;
      next = now + 2;
    } else {
      uint64_t dueQ = c->lastQ + iv;
      if (dueQ <= nowQ + (1u << (kQ - 1))) {
        *(c->level ? c->stepClr : c->stepSet) = c->stepMask;
        c->level ^= 1u;
        c->pos = c->pos + dir;
        c->lastQ = (nowQ > dueQ + iv) ? nowQ : dueQ;  // late (rate just went up): don't catch up in a burst
        dueQ = c->lastQ + iv;
      }
      next = (dueQ + ((1u << kQ) - 1)) >> kQ;
      if (next > now + kIdleCheckUs) next = now + kIdleCheckUs;
    }
  }
  uint64_t count = 0;
  gptimer_get_raw_count(timer, &count);
  if (next < count + 3) next = count + 3;  // an alarm in the past would never fire
  gptimer_alarm_config_t ac = {};
  ac.alarm_count = next;
  gptimer_set_alarm_action(timer, &ac);
  return false;
}

void pinRegs(gpio_num_t pin, uint32_t& mask, volatile uint32_t*& set, volatile uint32_t*& clr) {
  int p = static_cast<int>(pin);
  if (p < 32) {
    mask = 1u << p;
    set = reinterpret_cast<volatile uint32_t*>(GPIO_OUT_W1TS_REG);
    clr = reinterpret_cast<volatile uint32_t*>(GPIO_OUT_W1TC_REG);
  } else {
    mask = 1u << (p - 32);
    set = reinterpret_cast<volatile uint32_t*>(GPIO_OUT1_W1TS_REG);
    clr = reinterpret_cast<volatile uint32_t*>(GPIO_OUT1_W1TC_REG);
  }
}

// ---------------------------------------------------------------- WS2812 (RMT TX, inverted output)
// 10 MHz ticks. The fan transistor inverts the line, so the RMT output is inverted at the pin: the
// pin idles high, the transistor conducts and the LED data line idles low, as WS2812s expect.
constexpr int kMaxLeds = 96;
DRAM_ATTR uint8_t gLedBuf[kMaxLeds * 3];
DRAM_ATTR rmt_symbol_word_t gBit0, gBit1, gLatch;

size_t IRAM_ATTR ledEncode(const void* data, size_t size, size_t written, size_t freeSyms, rmt_symbol_word_t* out,
                           bool* done, void* arg) {
  (void)arg;
  const size_t total = size * 8;
  if (written >= total) {
    if (freeSyms < 1) return 0;
    out[0].val = gLatch.val;  // long low: the LEDs latch the new colours
    *done = true;
    return 1;
  }
  if (freeSyms < 8) return 0;
  const uint8_t* d = static_cast<const uint8_t*>(data);
  size_t n = 0;
  size_t byte = written / 8;
  while (byte < size && freeSyms - n >= 8) {
    uint8_t b = d[byte++];
    for (int i = 7; i >= 0; i--) out[n++].val = ((b >> i) & 1) ? gBit1.val : gBit0.val;
  }
  return n;
}

// ---------------------------------------------------------------- AM2302 (RMT RX + open-drain GPIO)
DRAM_ATTR rmt_symbol_word_t gAirSyms[64];

bool IRAM_ATTR airDone(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t* ed, void* arg) {
  (void)ch;
  BaseType_t woken = pdFALSE;
  uint32_t n = static_cast<uint32_t>(ed->num_symbols);
  xQueueSendFromISR(static_cast<QueueHandle_t>(arg), &n, &woken);
  return woken == pdTRUE;
}

// ---------------------------------------------------------------- the board
class E4Board : public Board {
 public:
  bool begin(std::string& err) override;
  void stepperSetRate(int ch, double stepsPerSec) override;
  int64_t stepperPosition(int ch) override;
  void motorsEnable(bool on) override {
    // Turning on: let the queued driver settings (current, microsteps, double-edge stepping) go out first.
    if (on && !enabled_ && uartOk_) uart_wait_tx_done(kTmcUart, pdMS_TO_TICKS(50));
    enabled_ = on;
    gpio_set_level(kEnablePin, on ? 0 : 1);
  }
  void tmcWrite(const uint8_t* datagram, int len) override;
  bool encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) override;
  int switchInput(int idx) override;
  float adcVolts(int ch) override;
  int am2302Read(uint8_t* levels, uint16_t* durUs, int max) override;
  void pwmSet(int ch, float duty) override;
  void pwmFrequency(int ch, float hz) override;
  void ledsShow(const uint8_t* grb, int count) override;

 private:
  bool initSteppers(std::string& err);
  bool initSpi(std::string& err);
  bool initUart(std::string& err);
  bool initAdc(std::string& err);
  bool initLeds(std::string& err);
  bool initAir(std::string& err);
  bool initPwm(std::string& err);

  spi_device_handle_t enc_[2] = {nullptr, nullptr};
  bool uartOk_ = false;
  bool enabled_ = false;
  adc_oneshot_unit_handle_t adc_ = nullptr;
  adc_cali_handle_t cali_ = nullptr;
  rmt_channel_handle_t ledTx_ = nullptr;
  rmt_encoder_handle_t ledEnc_ = nullptr;
  bool ledBusy_ = false;
  rmt_channel_handle_t airRx_ = nullptr;
  QueueHandle_t airQ_ = nullptr;
  bool pwmOk_ = false;
  float pwmHz_[2] = {25000, 100};
  static constexpr ledc_timer_bit_t kPwmRes[2] = {LEDC_TIMER_10_BIT, LEDC_TIMER_12_BIT};
};

#define TRY(x, what)                                                                    \
  do {                                                                                  \
    esp_err_t e_ = (x);                                                                 \
    if (e_ != ESP_OK) {                                                                 \
      err = std::string(what) + ": " + esp_err_to_name(e_);                             \
      ESP_LOGE(TAG, "%s", err.c_str());                                                 \
      return false;                                                                     \
    }                                                                                   \
  } while (0)

bool E4Board::begin(std::string& err) {
  std::string all;
  auto run = [&](bool ok, const std::string& e) {
    if (!ok) all += (all.empty() ? "" : "; ") + e;
  };
  std::string e;
  run(initSteppers(e), e);
  e.clear();
  run(initSpi(e), e);
  e.clear();
  run(initUart(e), e);
  e.clear();
  run(initAdc(e), e);
  e.clear();
  run(initPwm(e), e);
  e.clear();
  run(initLeds(e), e);
  e.clear();
  run(initAir(e), e);
  for (int i = 0; i < 2; i++) {
    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << kSwitchPin[i];
    g.mode = GPIO_MODE_INPUT;  // input-only pins; the board has pull-ups on the endstop inputs
    gpio_config(&g);
  }
  err = all;
  return all.empty();
}

bool E4Board::initSteppers(std::string& err) {
  for (int i = 0; i < 2; i++) {
    StepChannel& c = gStep[i];
    pinRegs(kStepPin[i], c.stepMask, c.stepSet, c.stepClr);
    pinRegs(kDirPin[i], c.dirMask, c.dirSet, c.dirClr);
    gptimer_config_t tc = {};
    tc.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    tc.direction = GPTIMER_COUNT_UP;
    tc.resolution_hz = 1000000;
    tc.intr_priority = 3;
    TRY(gptimer_new_timer(&tc, &c.timer), "step timer");
    gptimer_event_callbacks_t cbs = {};
    cbs.on_alarm = stepAlarm;
    TRY(gptimer_register_event_callbacks(c.timer, &cbs, &c), "step timer callback");
    TRY(gptimer_enable(c.timer), "step timer enable");
    gptimer_alarm_config_t ac = {};
    ac.alarm_count = 1000;
    TRY(gptimer_set_alarm_action(c.timer, &ac), "step timer alarm");
    TRY(gptimer_start(c.timer), "step timer start");
  }
  return true;
}

void E4Board::stepperSetRate(int ch, double rate) {
  if (ch < 0 || ch > 1) return;
  double r = std::fabs(rate);
  int32_t cmd = 0;
  if (std::isfinite(r) && r >= kMinStepRate) {
    r = std::min(r, kMaxStepRate);
    cmd = static_cast<int32_t>(std::lround(1e6 * (1 << kQ) / r));
    if (rate < 0) cmd = -cmd;
  }
  gStep[ch].cmd = cmd;
  gStep[ch].seq = gStep[ch].seq + 1;
}

int64_t E4Board::stepperPosition(int ch) {
  if (ch < 0 || ch > 1) return 0;
  StepChannel& c = gStep[ch];
  taskENTER_CRITICAL(&gPosMux);  // called from the motion task and (motor test) the net task
  int32_t raw = c.pos;
  c.base += static_cast<int32_t>(static_cast<uint32_t>(raw) - static_cast<uint32_t>(c.lastRaw));
  c.lastRaw = raw;
  int64_t v = c.base;
  taskEXIT_CRITICAL(&gPosMux);
  return v;
}

bool E4Board::initSpi(std::string& err) {
  spi_bus_config_t bus = {};
  bus.mosi_io_num = kSpiMosi;
  bus.miso_io_num = kSpiMiso;
  bus.sclk_io_num = kSpiSck;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 64;
  TRY(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_DISABLED), "encoder SPI bus");
  for (int i = 0; i < 2; i++) {
    spi_device_interface_config_t d = {};
    d.mode = 3;                         // MT6835: CPOL 1, CPHA 1
    d.clock_speed_hz = 2 * 1000 * 1000;  // conservative for the cable runs
    d.spics_io_num = kEncCsPin[i];
    d.queue_size = 2;
    TRY(spi_bus_add_device(SPI3_HOST, &d, &enc_[i]), i == 0 ? "azimuth encoder" : "altitude encoder");
  }
  return true;
}

bool E4Board::encoderTransfer(int idx, const uint8_t* tx, uint8_t* rx, int len) {
  if (idx < 0 || idx > 1 || !enc_[idx] || len <= 0 || len > 32) return false;
  spi_transaction_t t = {};
  t.length = static_cast<size_t>(len) * 8;
  t.tx_buffer = tx;
  t.rx_buffer = rx;
  return spi_device_polling_transmit(enc_[idx], &t) == ESP_OK;
}

bool E4Board::initUart(std::string& err) {
  uart_config_t u = {};
  u.baud_rate = 115200;
  u.data_bits = UART_DATA_8_BITS;
  u.parity = UART_PARITY_DISABLE;
  u.stop_bits = UART_STOP_BITS_1;
  u.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  u.source_clk = UART_SCLK_DEFAULT;
  TRY(uart_driver_install(kTmcUart, 256, 1024, 0, nullptr, 0), "driver UART");
  TRY(uart_param_config(kTmcUart, &u), "driver UART config");
  TRY(uart_set_pin(kTmcUart, kTmcTxPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), "driver UART pin");
  // On the E4, GPIO15 also feeds the Z-MIN input filter (100 ohm + 100 nF): drive it hard for clean bits.
  gpio_set_drive_capability(kTmcTxPin, GPIO_DRIVE_CAP_3);
  uartOk_ = true;
  return true;
}

void E4Board::tmcWrite(const uint8_t* d, int len) {
  if (uartOk_ && len > 0) uart_write_bytes(kTmcUart, d, static_cast<size_t>(len));
}

int E4Board::switchInput(int idx) {
  if (idx < 0 || idx > 1) return -1;
  return gpio_get_level(kSwitchPin[idx]);
}

bool E4Board::initAdc(std::string& err) {
  adc_oneshot_unit_init_cfg_t ic = {};
  ic.unit_id = ADC_UNIT_1;
  ic.ulp_mode = ADC_ULP_MODE_DISABLE;
  TRY(adc_oneshot_new_unit(&ic, &adc_), "ADC");
  adc_oneshot_chan_cfg_t cc = {};
  cc.atten = ADC_ATTEN_DB_12;
  cc.bitwidth = ADC_BITWIDTH_12;
  for (adc_channel_t ch : kAdcChannel) TRY(adc_oneshot_config_channel(adc_, ch, &cc), "ADC channel");
  adc_cali_line_fitting_config_t lc = {};
  lc.unit_id = ADC_UNIT_1;
  lc.atten = ADC_ATTEN_DB_12;
  lc.bitwidth = ADC_BITWIDTH_12;
  lc.default_vref = 1100;
  if (adc_cali_create_scheme_line_fitting(&lc, &cali_) != ESP_OK) {
    cali_ = nullptr;
    ESP_LOGW(TAG, "ADC calibration unavailable; temperatures and battery voltage will be less accurate");
  }
  return true;
}

float E4Board::adcVolts(int ch) {
  if (ch < 0 || ch > 1 || !adc_) return NAN;
  int sum = 0, n = 0;
  for (int i = 0; i < 32; i++) {
    int raw = 0;
    if (adc_oneshot_read(adc_, kAdcChannel[ch], &raw) != ESP_OK) continue;
    int mv = 0;
    if (cali_) {
      if (adc_cali_raw_to_voltage(cali_, raw, &mv) != ESP_OK) continue;
    } else {
      mv = raw * 3100 / 4095;
    }
    sum += mv;
    n++;
  }
  if (n == 0) return NAN;
  return static_cast<float>(sum) / static_cast<float>(n) / 1000.0f;
}

bool E4Board::initPwm(std::string& err) {
  const gpio_num_t pins[2] = {kFanPin, kHeaterPin};
  for (int i = 0; i < 2; i++) {
    ledc_timer_config_t t = {};
    t.speed_mode = LEDC_LOW_SPEED_MODE;
    t.duty_resolution = kPwmRes[i];
    t.timer_num = static_cast<ledc_timer_t>(i);
    t.freq_hz = static_cast<uint32_t>(pwmHz_[i]);
    t.clk_cfg = LEDC_AUTO_CLK;
    TRY(ledc_timer_config(&t), i == 0 ? "fan PWM timer" : "heater PWM timer");
    ledc_channel_config_t c = {};
    c.gpio_num = pins[i];
    c.speed_mode = LEDC_LOW_SPEED_MODE;
    c.channel = static_cast<ledc_channel_t>(i);
    c.timer_sel = static_cast<ledc_timer_t>(i);
    c.duty = 0;
    c.hpoint = 0;
    TRY(ledc_channel_config(&c), i == 0 ? "fan PWM" : "heater PWM");
  }
  pwmOk_ = true;
  return true;
}

void E4Board::pwmSet(int ch, float duty) {
  if (ch < 0 || ch > 1 || !pwmOk_) return;
  if (!std::isfinite(duty)) duty = 0;
  duty = std::clamp(duty, 0.0f, 1.0f);
  uint32_t full = 1u << kPwmRes[ch];
  uint32_t v = duty >= 0.999f ? full : static_cast<uint32_t>(std::lround(duty * static_cast<float>(full)));
  ledc_set_duty(LEDC_LOW_SPEED_MODE, static_cast<ledc_channel_t>(ch), v);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, static_cast<ledc_channel_t>(ch));
}

void E4Board::pwmFrequency(int ch, float hz) {
  if (ch < 0 || ch > 1 || !pwmOk_ || !(hz >= 10.0f && hz <= 40000.0f)) return;
  if (std::fabs(hz - pwmHz_[ch]) < 0.5f) return;
  if (ledc_set_freq(LEDC_LOW_SPEED_MODE, static_cast<ledc_timer_t>(ch), static_cast<uint32_t>(hz)) == ESP_OK) {
    pwmHz_[ch] = hz;
  }
}

bool E4Board::initLeds(std::string& err) {
  // WS2812 timing at 10 MHz: 0 = 0.4 us high + 0.85 us low, 1 = 0.8 us high + 0.45 us low; latch 300 us low.
  gBit0.level0 = 1;
  gBit0.duration0 = 4;
  gBit0.level1 = 0;
  gBit0.duration1 = 9;
  gBit1.level0 = 1;
  gBit1.duration0 = 8;
  gBit1.level1 = 0;
  gBit1.duration1 = 5;
  gLatch.level0 = 0;
  gLatch.duration0 = 1500;
  gLatch.level1 = 0;
  gLatch.duration1 = 1500;
  rmt_tx_channel_config_t tc = {};
  tc.gpio_num = kLedPin;
  tc.clk_src = RMT_CLK_SRC_DEFAULT;
  tc.resolution_hz = 10 * 1000 * 1000;
  tc.mem_block_symbols = 128;
  tc.trans_queue_depth = 2;
  tc.intr_priority = 1;
  tc.flags.invert_out = 1;
  tc.flags.init_level = 0;
  TRY(rmt_new_tx_channel(&tc, &ledTx_), "LED output");
  rmt_simple_encoder_config_t ec = {};
  ec.callback = ledEncode;
  ec.arg = nullptr;
  ec.min_chunk_size = 8;
  TRY(rmt_new_simple_encoder(&ec, &ledEnc_), "LED encoder");
  TRY(rmt_enable(ledTx_), "LED output enable");
  return true;
}

void E4Board::ledsShow(const uint8_t* grb, int count) {
  if (!ledTx_ || !ledEnc_ || count <= 0) return;
  int n = std::min(count, kMaxLeds);
  if (ledBusy_ && rmt_tx_wait_all_done(ledTx_, 30) != ESP_OK) return;  // previous frame still going: skip
  std::memcpy(gLedBuf, grb, static_cast<size_t>(n) * 3);
  rmt_transmit_config_t t = {};
  t.loop_count = 0;
  t.flags.eot_level = 0;
  ledBusy_ = rmt_transmit(ledTx_, ledEnc_, gLedBuf, static_cast<size_t>(n) * 3, &t) == ESP_OK;
}

bool E4Board::initAir(std::string& err) {
  rmt_rx_channel_config_t rc = {};
  rc.gpio_num = kAirPin;
  rc.clk_src = RMT_CLK_SRC_DEFAULT;
  rc.resolution_hz = 1000 * 1000;
  rc.mem_block_symbols = 64;
  rc.intr_priority = 1;
  TRY(rmt_new_rx_channel(&rc, &airRx_), "air sensor input");
  airQ_ = xQueueCreate(1, sizeof(uint32_t));
  if (!airQ_) {
    err = "air sensor queue";
    return false;
  }
  rmt_rx_event_callbacks_t cb = {};
  cb.on_recv_done = airDone;
  TRY(rmt_rx_register_event_callbacks(airRx_, &cb, airQ_), "air sensor callback");
  TRY(rmt_enable(airRx_), "air sensor enable");
  // The RMT input stays connected; the pin also becomes an open-drain output for the start pulse.
  gpio_set_level(kAirPin, 1);
  TRY(gpio_set_direction(kAirPin, GPIO_MODE_INPUT_OUTPUT_OD), "air sensor pin");
  gpio_set_pull_mode(kAirPin, GPIO_PULLUP_ONLY);
  return true;
}

int E4Board::am2302Read(uint8_t* levels, uint16_t* durUs, int max) {
  if (!airRx_) return -1;
  xQueueReset(airQ_);
  // Start signal: at least 1 ms low, then release; the sensor answers 20-40 us later.
  gpio_set_level(kAirPin, 0);
  vTaskDelay(pdMS_TO_TICKS(2));
  rmt_receive_config_t rc = {};
  rc.signal_range_min_ns = 2000;      // glitch filter
  rc.signal_range_max_ns = 3000000;   // a level held this long ends the frame
  vTaskSuspendAll();                  // no task switch between arming the receiver and releasing the line
  esp_err_t e = rmt_receive(airRx_, gAirSyms, sizeof(gAirSyms), &rc);
  gpio_set_level(kAirPin, 1);
  xTaskResumeAll();
  if (e != ESP_OK) {
    rmt_disable(airRx_);
    rmt_enable(airRx_);
    return -1;
  }
  uint32_t n = 0;
  if (xQueueReceive(airQ_, &n, pdMS_TO_TICKS(40)) != pdTRUE) {
    rmt_disable(airRx_);  // abort the pending receive
    rmt_enable(airRx_);
    return 0;
  }
  int k = 0;
  for (uint32_t i = 0; i < n && i < 64 && k + 2 <= max; i++) {
    const rmt_symbol_word_t s = gAirSyms[i];
    if (s.duration0 == 0) break;
    levels[k] = static_cast<uint8_t>(s.level0);
    durUs[k] = static_cast<uint16_t>(s.duration0);
    k++;
    if (s.duration1 == 0) break;
    levels[k] = static_cast<uint8_t>(s.level1);
    durUs[k] = static_cast<uint16_t>(s.duration1);
    k++;
  }
  return k;
}

}  // namespace

void earlyPinInit() {
  // Drivers off first (enable is active low), then quiet step/dir lines and power outputs off.
  gpio_set_level(kEnablePin, 1);
  gpio_config_t g = {};
  g.pin_bit_mask = 1ULL << kEnablePin;
  g.mode = GPIO_MODE_OUTPUT;
  gpio_config(&g);
  gpio_set_level(kEnablePin, 1);
  uint64_t mask = (1ULL << kFanPin) | (1ULL << kHeaterPin);
  for (int i = 0; i < 4; i++) mask |= (1ULL << kStepPin[i]) | (1ULL << kDirPin[i]);
  g.pin_bit_mask = mask;
  gpio_config(&g);
  for (int i = 0; i < 4; i++) {
    gpio_set_level(kStepPin[i], 0);
    gpio_set_level(kDirPin[i], 0);
  }
  gpio_set_level(kFanPin, 0);
  gpio_set_level(kHeaterPin, 0);
}

Board* makeBoard() {
  static E4Board board;
  return &board;
}

}  // namespace dob::esp32
