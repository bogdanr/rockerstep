// The USB port of the board (UART0 behind a USB-serial chip): log output, and net::UsbPort for the
// installer page.
#pragma once
#include "app/app.h"

namespace dob::esp32 {

void startUsbSerial(app::App& app);

}  // namespace dob::esp32
