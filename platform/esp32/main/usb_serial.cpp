#include "usb_serial.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net/usb.h"
#include "sdkconfig.h"

namespace dob::esp32 {

namespace {
constexpr uart_port_t kPort = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
const char* TAG = "usb";

// Log text and replies share the wire: a reply goes out in one piece.
std::mutex gWire;

int logPrint(const char* fmt, va_list args) {
  std::lock_guard<std::mutex> lk(gWire);
  int n = vprintf(fmt, args);
  fflush(stdout);
  return n;
}

void usbTask(void* arg) {
  static net::UsbPort port(*static_cast<app::App*>(arg), [](const std::string& bytes) {
    std::lock_guard<std::mutex> lk(gWire);
    uart_write_bytes(kPort, bytes.data(), bytes.size());
    uart_wait_tx_done(kPort, pdMS_TO_TICKS(1000));
  });
  uint8_t buf[128];
  for (;;) {
    int n = uart_read_bytes(kPort, buf, 1, pdMS_TO_TICKS(100));
    if (n > 0) {
      size_t more = 0;
      uart_get_buffered_data_len(kPort, &more);
      if (more > sizeof(buf) - 1) more = sizeof(buf) - 1;
      if (more) {
        int k = uart_read_bytes(kPort, buf + 1, more, 0);
        if (k > 0) n += k;
      }
      port.feed(buf, static_cast<size_t>(n));
    }
    port.poll();
  }
}
}  // namespace

void startUsbSerial(app::App& app) {
  // No transmit buffer: the driver then shares the port with the console's own writes.
  esp_err_t e = uart_driver_install(kPort, 1024, 0, 0, nullptr, 0);
  if (e != ESP_OK) {
    ESP_LOGW(TAG, "no requests over USB: %s", esp_err_to_name(e));
    return;
  }
  esp_log_set_vprintf(logPrint);
  xTaskCreatePinnedToCore(usbTask, "usb", 6144, &app, 2, nullptr, 0);
}

}  // namespace dob::esp32
