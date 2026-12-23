// Rockerstep firmware entry point for the ESP32 (FYSETC E4), and for the QEMU build.
//
// Tasks:
//   core 1: step ISRs (GPTimer), motion 500 Hz (encoders + control), planner 20 Hz (sky maths),
//           aux 10 Hz (sensors, thermal, LEDs, driver refresh, saving settings)
//   core 0: WiFi/lwIP, net (one select() loop for HTTP/WebSocket, Alpaca, LX200, DNS, discovery)
#include <algorithm>
#include <string>

#include "app/app.h"
#include "board.h"
#include "esp_event.h"
#include "esp_hal.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net/server.h"
#include "network.h"
#include "nvs_flash.h"
#include "usb_serial.h"

namespace {

using namespace dob;
const char* TAG = "main";

esp32::Board* gBoard = nullptr;
app::App* gApp = nullptr;
net::Server* gServer = nullptr;
SemaphoreHandle_t gBoardReady = nullptr;
std::string gBoardErr;

void boardInitTask(void*) {
  std::string err;
  if (!gBoard->begin(err)) gBoardErr = err;
  xSemaphoreGive(gBoardReady);
  vTaskDelete(nullptr);
}

// Loop timing, reported once a minute after start-up and whenever a loop runs too long (rate limited).
// Lets the bench test show how much of each period the maths takes on the real chip.
struct LoopTimer {
  const char* name;
  int64_t warnUs;
  int64_t sum = 0, max = 0, n = 0, reportAt = 60 * 1000000LL, lastWarn = -1000000000LL;
  void add(int64_t start, int64_t end) {
    int64_t us = end - start;
    sum += us;
    n++;
    if (us > max) max = us;
    if (us > warnUs && end - lastWarn > 600 * 1000000LL) {
      lastWarn = end;
      gApp->log("%s loop took %lld us (budget %lld us)", name, static_cast<long long>(us),
                static_cast<long long>(warnUs));
    }
    if (reportAt && end > reportAt) {
      reportAt = 0;
      gApp->log("%s loop: average %lld us, longest %lld us", name, static_cast<long long>(n ? sum / n : 0),
                static_cast<long long>(max));
    }
  }
};

void motionTask(void*) {
  LoopTimer timer{"motion", 1000};
  TickType_t last = xTaskGetTickCount();
  int64_t prev = esp_timer_get_time();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(2));
    int64_t now = esp_timer_get_time();
    double dt = std::clamp(static_cast<double>(now - prev) * 1e-6, 0.0, 0.05);
    prev = now;
    gBoard->motionHook(dt);
    gApp->motionTick();
    timer.add(now, esp_timer_get_time());
  }
}

void plannerTask(void*) {
  LoopTimer timer{"planner", 25000};
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(50));
    int64_t t0 = esp_timer_get_time();
    gApp->plannerTick();
    timer.add(t0, esp_timer_get_time());
  }
}

void auxTask(void*) {
  LoopTimer timer{"aux", 80000};
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(100));
    int64_t t0 = esp_timer_get_time();
    gApp->auxTick();
    timer.add(t0, esp_timer_get_time());
  }
}

void netTask(void*) {
  for (;;) {
    int64_t t0 = esp_timer_get_time();
    gServer->poll(20);
    // poll() normally waits in select(); if it ever returns at once (socket error), don't starve core 0.
    if (esp_timer_get_time() - t0 < 1000) vTaskDelay(1);
  }
}

}  // namespace

extern "C" void app_main(void) {
  esp32::earlyPinInit();

  // Default NVS partition: WiFi calibration data (our own settings live in the "store" partition).
  esp_err_t e = nvs_flash_init();
  if (e != ESP_OK) {  // full, newer format, or pages left by another firmware (e.g. OnStepX)
    ESP_LOGW(TAG, "nvs: %s, erasing it", esp_err_to_name(e));
    nvs_flash_erase();
    e = nvs_flash_init();
  }
  if (e != ESP_OK) ESP_LOGE(TAG, "nvs: %s", esp_err_to_name(e));
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());

  // Board devices from a core-1 task, so their interrupts run on core 1.
  ESP_LOGI(TAG, "starting the board");
  gBoard = esp32::makeBoard();
  gBoardReady = xSemaphoreCreateBinary();
  xTaskCreatePinnedToCore(boardInitTask, "boardinit", 4096, nullptr, 15, nullptr, 1);
  xSemaphoreTake(gBoardReady, portMAX_DELAY);
  if (!gBoardErr.empty()) ESP_LOGE(TAG, "hardware: %s", gBoardErr.c_str());

  ESP_LOGI(TAG, "starting the network");
  esp32::Network* network = esp32::makeNetwork();
  network->begin();
  static esp32::EspHal hal(*gBoard, *network);
  std::string storeErr;
  hal.beginStore(storeErr);

  ESP_LOGI(TAG, "starting the application");
  static app::App application(hal);
  gApp = &application;
  gBoard->attach(application);
  application.begin();  // loads settings, starts the hotspot / home WiFi
  if (!gBoardErr.empty()) application.log("hardware problem: %s", gBoardErr.c_str());
  if (!storeErr.empty()) application.log("%s (settings will not be kept)", storeErr.c_str());

  net::ServerConfig sc;
  sc.httpPort = 80;
  sc.alpacaPort = 11111;
  sc.lx200PortA = 4030;
  sc.lx200PortB = 9999;
  sc.discoveryPort = 32227;
  sc.captiveIpv4 = network->captiveIpv4();
  sc.dnsPort = sc.captiveIpv4 ? 53 : 0;
  sc.maxClients = 9;  // lwIP has 16 sockets: 6 listening/UDP + 9 clients + 1 spare
  sc.statePeriodMs = 100;
  if (gBoard->simulated()) {
    sc.rpcHook = [](const std::string& m, const json::Value& a, app::RpcResult& out) { return gBoard->rpc(m, a, out); };
  }
  static net::Server server(application, sc);
  gServer = &server;
  std::string err;
  if (!server.start(err)) {
    ESP_LOGE(TAG, "server: %s", err.c_str());
    application.log("network server: %s", err.c_str());
  }

  esp32::startUsbSerial(application);

  xTaskCreatePinnedToCore(motionTask, "motion", 6144, nullptr, 20, nullptr, 1);
  xTaskCreatePinnedToCore(plannerTask, "planner", 8192, nullptr, 12, nullptr, 1);
  xTaskCreatePinnedToCore(auxTask, "aux", 8192, nullptr, 6, nullptr, 1);
  xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 5, nullptr, 0);
  ESP_LOGI(TAG, "Rockerstep %s running", app::kFirmwareVersion);
}
