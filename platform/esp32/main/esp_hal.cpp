#include "esp_hal.h"

#include <cstring>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"

namespace dob::esp32 {
namespace {
const char* TAG = "hal";
constexpr const char* kStorePartition = "store";
constexpr size_t kImageCheckBytes = 112;  // image header + first segment header + app description up to the name

const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "reset pin";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brown-out (supply voltage dipped)";
    case ESP_RST_SDIO: return "SDIO";
    default: return "unknown";
  }
}
}  // namespace

int64_t EspHal::monoUs() { return esp_timer_get_time(); }

// ---------------------------------------------------------------- store

bool EspHal::beginStore(std::string& err) {
  esp_err_t e = nvs_flash_init_partition(kStorePartition);
  if (e != ESP_OK && e != ESP_ERR_NOT_FOUND) {
    ESP_LOGW(TAG, "settings store unusable (%s): erasing it", esp_err_to_name(e));
    nvs_flash_erase_partition(kStorePartition);
    e = nvs_flash_init_partition(kStorePartition);
  }
  if (e == ESP_OK) e = nvs_open_from_partition(kStorePartition, "dob", NVS_READWRITE, &nvs_);
  if (e != ESP_OK) {
    err = std::string("settings store: ") + esp_err_to_name(e);
    ESP_LOGE(TAG, "%s", err.c_str());
    return false;
  }
  nvsOk_ = true;
  return true;
}

bool EspHal::storeGet(const char* key, std::string& out) {
  if (!nvsOk_) return false;
  size_t len = 0;
  if (nvs_get_blob(nvs_, key, nullptr, &len) != ESP_OK) return false;
  out.assign(len, '\0');
  if (len && nvs_get_blob(nvs_, key, out.data(), &len) != ESP_OK) return false;
  out.resize(len);
  return true;
}

bool EspHal::storeSet(const char* key, const std::string& value) {
  if (!nvsOk_ || std::strlen(key) > 15) return false;
  esp_err_t e = nvs_set_blob(nvs_, key, value.data(), value.size());
  if (e == ESP_OK) e = nvs_commit(nvs_);
  if (e != ESP_OK) ESP_LOGE(TAG, "store %s: %s", key, esp_err_to_name(e));
  return e == ESP_OK;
}

bool EspHal::storeErase(const char* key) {
  if (!nvsOk_) return false;
  esp_err_t e = nvs_erase_key(nvs_, key);
  if (e == ESP_ERR_NVS_NOT_FOUND) return true;
  if (e == ESP_OK) e = nvs_commit(nvs_);
  return e == ESP_OK;
}

void EspHal::storeEraseAll() {
  if (!nvsOk_) return;
  nvs_erase_all(nvs_);
  nvs_commit(nvs_);
}

// ---------------------------------------------------------------- firmware update

bool EspHal::checkImageStart(const uint8_t* d, size_t n, const char* project, std::string& err) {
  if (n < kImageCheckBytes) {
    err = "file too short";
    return false;
  }
  if (d[0] != 0xE9) {
    err = "not an ESP32 firmware file";
    return false;
  }
  uint16_t chip = static_cast<uint16_t>(d[12] | (d[13] << 8));
  if (chip != 0) {  // ESP_CHIP_ID_ESP32
    err = "firmware for a different chip (not the plain ESP32)";
    return false;
  }
  uint32_t magic = static_cast<uint32_t>(d[32]) | (static_cast<uint32_t>(d[33]) << 8) |
                   (static_cast<uint32_t>(d[34]) << 16) | (static_cast<uint32_t>(d[35]) << 24);
  if (magic != 0xABCD5432u) {  // ESP_APP_DESC_MAGIC_WORD
    err = "not an application image (bootloader or data file?)";
    return false;
  }
  char name[33];
  std::memcpy(name, d + 80, 32);
  name[32] = 0;
  if (std::strcmp(name, project) != 0) {
    err = std::string("this is firmware for \"") + name + "\", not for this telescope";
    return false;
  }
  return true;
}

bool EspHal::otaBegin(size_t total, std::string& err) {
  otaAbort();
  const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr);
  if (!p) {
    err = "no update partition";
    return false;
  }
  if (total < 4096 || total > p->size) {
    err = "file size does not fit a firmware image";
    return false;
  }
  esp_err_t e = esp_ota_begin(p, OTA_WITH_SEQUENTIAL_WRITES, &ota_);
  if (e == ESP_ERR_OTA_ROLLBACK_INVALID_STATE) {
    err = "the firmware now running has not confirmed itself yet (it does 30 s after the web page has "
          "connected to it); wait a minute and try again";
    return false;
  }
  if (e != ESP_OK) {
    err = std::string("cannot start the update: ") + esp_err_to_name(e);
    return false;
  }
  otaPart_ = p;
  otaOpen_ = true;
  otaChecked_ = false;
  otaTotal_ = total;
  otaBytes_ = 0;
  otaHead_.clear();
  ESP_LOGI(TAG, "update: %u bytes into %s", static_cast<unsigned>(total), p->label);
  return true;
}

bool EspHal::otaWrite(const uint8_t* d, size_t n, std::string& err) {
  if (!otaOpen_) {
    err = "no update in progress";
    return false;
  }
  if (otaBytes_ + n > otaTotal_) {
    err = "more data than announced";
    otaAbort();
    return false;
  }
  if (!otaChecked_) {
    size_t take = std::min(n, kImageCheckBytes - otaHead_.size());
    otaHead_.append(reinterpret_cast<const char*>(d), take);
    if (otaHead_.size() >= kImageCheckBytes) {
      if (!checkImageStart(reinterpret_cast<const uint8_t*>(otaHead_.data()), otaHead_.size(),
                           esp_app_get_description()->project_name, err)) {
        otaAbort();
        return false;
      }
      otaChecked_ = true;
    }
  }
  esp_err_t e = esp_ota_write(ota_, d, n);
  if (e != ESP_OK) {
    err = std::string("write failed: ") + esp_err_to_name(e);
    otaAbort();
    return false;
  }
  otaBytes_ += n;
  return true;
}

bool EspHal::otaEnd(std::string& err) {
  if (!otaOpen_) {
    err = "no update in progress";
    return false;
  }
  if (otaBytes_ != otaTotal_ || !otaChecked_) {
    err = "incomplete file";
    otaAbort();
    return false;
  }
  otaOpen_ = false;
  esp_err_t e = esp_ota_end(ota_);
  if (e != ESP_OK) {
    err = e == ESP_ERR_OTA_VALIDATE_FAILED ? "the file is damaged (checksum failed)" : esp_err_to_name(e);
    return false;
  }
  e = esp_ota_set_boot_partition(otaPart_);
  if (e != ESP_OK) {
    err = std::string("cannot select the new firmware: ") + esp_err_to_name(e);
    return false;
  }
  ESP_LOGI(TAG, "update written; the new firmware starts after the restart");
  return true;
}

void EspHal::otaAbort() {
  if (otaOpen_) esp_ota_abort(ota_);
  otaOpen_ = false;
}

void EspHal::otaMarkValid() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) ESP_LOGI(TAG, "new firmware confirmed");
  }
}

void EspHal::reboot() {
  ESP_LOGI(TAG, "restarting");
  esp_restart();
}

// ---------------------------------------------------------------- system info

app::SysInfo EspHal::sysInfo() {
  app::SysInfo s;
  const esp_app_desc_t* d = esp_app_get_description();
  s.fwVersion = app::kFirmwareVersion;
  s.buildDate = std::string(d->date) + " " + d->time;
  s.idfVersion = esp_get_idf_version();
  esp_chip_info_t ci;
  esp_chip_info(&ci);
  char chip[48];
  std::snprintf(chip, sizeof(chip), "ESP32 rev %d.%d, %d cores", ci.revision / 100, ci.revision % 100, ci.cores);
  s.chip = chip;
  s.resetReason = resetReasonName(esp_reset_reason());
  s.heapFree = static_cast<uint32_t>(esp_get_free_heap_size());
  s.heapMin = static_cast<uint32_t>(esp_get_minimum_free_heap_size());
  s.heapLargest = static_cast<uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  s.uptimeUs = esp_timer_get_time();
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
  char m[13];
  std::snprintf(m, sizeof(m), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  s.mac = m;
  s.simulator = board_.simulated();
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  s.otaPendingVerify = run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  if (run) s.partition = run->label;
  return s;
}

}  // namespace dob::esp32
