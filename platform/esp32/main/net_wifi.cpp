// WiFi on the board: the telescope's own hotspot plus (optionally) home WiFi.
//
// - The hotspot is on by default all the time (settings: apAlways). Its DHCP server hands out
//   192.168.4.1 as the DNS server, where the captive-portal DNS of core/net answers.
// - Home networks (up to 3): scan, join the strongest known one. Retries never scan while a phone is
//   connected to the hotspot (a scan briefly takes the radio off the hotspot's channel), except
//   right after the user changed the WiFi settings.
// - Scans for the web interface run in the background (wifi.scan returns at once).
// - Power saving is off (lower latency for the web interface and the apps).
// - mDNS name <hostname>.local and internet time (SNTP) when home WiFi is up.
//
// Threading: the event handler (default event loop task, small stack) only records what happened.
// Everything else - driver calls, scan results, connecting - runs in the "wifimgr" task, which never
// holds the lock while it calls the driver.
#include <sys/time.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network.h"
#if __has_include("mdns.h")
#include "mdns.h"
#define DOB_HAVE_MDNS 1
#endif

namespace dob::esp32 {
namespace {

const char* TAG = "wifi";
std::atomic<bool> gNtpSynced{false};

void onNtpSync(struct timeval*) { gNtpSynced = true; }

std::string ipString(const esp_ip4_addr_t& a) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), IPSTR, IP2STR(&a));
  return buf;
}

int64_t nowUs() { return esp_timer_get_time(); }

// Channels 12 and 13 are not allowed in the driver's default (world-safe) country setting; an AP
// configuration with them is refused and the hotspot would come up with the driver's defaults.
int safeChannel(int ch) { return std::clamp(ch, 1, 11); }

class WifiNet : public Network {
 public:
  void begin() override;
  void apply(const app::WifiConfig& cfg) override;
  app::WifiStatus status() override;
  std::vector<app::WifiNetwork> scan(bool start, bool& scanning) override;
  bool ntpTime(int64_t& unixUs) override;
  uint32_t captiveIpv4() const override { return 0xC0A80401u; }  // 192.168.4.1

 private:
  enum class Sta { Off, Scanning, Connecting, Connected, Waiting };
  static void onEventThunk(void* arg, esp_event_base_t base, int32_t id, void* data) {
    static_cast<WifiNet*>(arg)->onEvent(base, id, data);
  }
  static void taskThunk(void* arg) { static_cast<WifiNet*>(arg)->loop(); }
  void onEvent(esp_event_base_t base, int32_t id, void* data);
  void loop();
  void step();
  void configure(const app::WifiConfig& cfg, bool disconnectSta);
  std::vector<wifi_ap_record_t> takeScanRecords();
  static std::vector<app::WifiNetwork> listFrom(const std::vector<wifi_ap_record_t>& recs);
  void waitLocked(int64_t delayUs);

  std::mutex mu_;
  app::WifiConfig cfg_;
  bool haveCfg_ = false, started_ = false, reconfigure_ = false, forceTry_ = false;
  esp_netif_t* apIf_ = nullptr;
  esp_netif_t* staIf_ = nullptr;
  Sta sta_ = Sta::Off;
  int64_t stateSinceUs_ = 0, nextTryUs_ = 0;
  int failures_ = 0, reconnects_ = 0;
  // Events recorded by the handler, handled by the manager task.
  bool evScanDone_ = false, evDisconnected_ = false;
  int evReason_ = 0;
  // Scan for the web interface: requested / running.
  bool userScanWanted_ = false, userScan_ = false;
  int64_t userScanSinceUs_ = 0;
  bool apOn_ = true;
  int apClients_ = 0;
  std::string staSsid_, staIp_;
  int staRssi_ = 0;
  std::vector<app::WifiNetwork> lastScan_;
};

void WifiNet::begin() {
  apIf_ = esp_netif_create_default_wifi_ap();
  staIf_ = esp_netif_create_default_wifi_sta();
  wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&ic));
  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // our settings live in the store partition
  ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &onEventThunk, this, nullptr));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, &onEventThunk, this, nullptr));

  esp_sntp_config_t sc = {};
  sc.smooth_sync = false;
  sc.server_from_dhcp = false;
  sc.wait_for_sync = true;
  sc.start = true;
  sc.sync_cb = onNtpSync;
  sc.renew_servers_after_new_IP = false;
  sc.ip_event_to_renew = IP_EVENT_STA_GOT_IP;
  sc.index_of_first_server = 0;
  sc.num_of_servers = 1;
  sc.servers[0] = "pool.ntp.org";
  if (esp_netif_sntp_init(&sc) != ESP_OK) ESP_LOGW(TAG, "SNTP not started");

#ifdef DOB_HAVE_MDNS
  if (mdns_init() == ESP_OK) {
    mdns_instance_name_set("Rockerstep");
    mdns_service_add("Rockerstep", "_http", "_tcp", 80, nullptr, 0);
  } else {
    ESP_LOGW(TAG, "mDNS not started");
  }
#endif
  xTaskCreatePinnedToCore(taskThunk, "wifimgr", 6144, this, 3, nullptr, 0);
}

void WifiNet::apply(const app::WifiConfig& cfg) {
  std::lock_guard<std::mutex> lk(mu_);
  // Only the list of known networks changed, and the one in use is still on it: keep the connection.
  if (haveCfg_ && !reconfigure_ && sta_ == Sta::Connected && cfg.apSsid == cfg_.apSsid && cfg.apPass == cfg_.apPass &&
      cfg.apChannel == cfg_.apChannel && cfg.apAlways == cfg_.apAlways && cfg.hostname == cfg_.hostname) {
    auto passOf = [this](const app::WifiConfig& c) {
      for (const auto& n : c.sta)
        if (n.ssid == staSsid_) return n.pass;
      return std::string("\n");  // not on the list
    };
    if (passOf(cfg) != "\n" && passOf(cfg) == passOf(cfg_)) {
      cfg_ = cfg;
      return;
    }
  }
  cfg_ = cfg;
  haveCfg_ = true;
  reconfigure_ = true;
  forceTry_ = true;  // the user just changed the settings (or we just booted): try home WiFi now
}

// Applies cfg to the driver. Called by the manager task without the lock held.
void WifiNet::configure(const app::WifiConfig& cfg, bool disconnectSta) {
  wifi_config_t ap = {};
  std::string ssid = cfg.apSsid.empty() ? std::string("Rockerstep") : cfg.apSsid.substr(0, 32);
  std::memcpy(ap.ap.ssid, ssid.data(), ssid.size());
  ap.ap.ssid_len = static_cast<uint8_t>(ssid.size());
  ap.ap.channel = static_cast<uint8_t>(safeChannel(cfg.apChannel));
  ap.ap.max_connection = 6;
  ap.ap.beacon_interval = 100;
  if (cfg.apPass.size() >= 8 && cfg.apPass.size() <= 63) {
    std::memcpy(ap.ap.password, cfg.apPass.data(), cfg.apPass.size());
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
  } else {
    if (!cfg.apPass.empty()) ESP_LOGW(TAG, "hotspot password must be 8-63 characters; hotspot is open");
    ap.ap.authmode = WIFI_AUTH_OPEN;
  }
  ap.ap.pmf_cfg.required = false;

  const char* host = cfg.hostname.empty() ? "rockerstep" : cfg.hostname.c_str();
  esp_netif_set_hostname(staIf_, host);
#ifdef DOB_HAVE_MDNS
  mdns_hostname_set(host);
#endif
  if (disconnectSta) esp_wifi_disconnect();
  esp_wifi_set_mode(WIFI_MODE_APSTA);
  esp_err_t e = esp_wifi_set_config(WIFI_IF_AP, &ap);
  if (e != ESP_OK) {
    // Never leave the hotspot with the driver's default name and no password.
    ESP_LOGE(TAG, "hotspot config: %s; retrying on channel 6", esp_err_to_name(e));
    ap.ap.channel = 6;
    e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (e != ESP_OK) ESP_LOGE(TAG, "hotspot config: %s", esp_err_to_name(e));
  }
  if (!started_) {
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    started_ = true;
    ESP_LOGI(TAG, "hotspot \"%s\" on channel %d", ssid.c_str(), ap.ap.channel);
  }
}

void WifiNet::waitLocked(int64_t delayUs) {
  sta_ = Sta::Waiting;
  stateSinceUs_ = nowUs();
  nextTryUs_ = stateSinceUs_ + delayUs;
}

std::vector<wifi_ap_record_t> WifiNet::takeScanRecords() {
  uint16_t n = 0;
  esp_wifi_scan_get_ap_num(&n);
  n = std::min<uint16_t>(n, 24);
  std::vector<wifi_ap_record_t> recs(n);
  if (n) esp_wifi_scan_get_ap_records(&n, recs.data());
  recs.resize(n);
  esp_wifi_clear_ap_list();
  return recs;
}

std::vector<app::WifiNetwork> WifiNet::listFrom(const std::vector<wifi_ap_record_t>& recs) {
  std::vector<app::WifiNetwork> out;
  for (const auto& r : recs) {
    std::string ssid(reinterpret_cast<const char*>(r.ssid));
    if (ssid.empty()) continue;
    bool dup = false;
    for (auto& o : out) {
      if (o.ssid == ssid) {
        o.rssi = std::max(o.rssi, static_cast<int>(r.rssi));
        dup = true;
      }
    }
    if (!dup) out.push_back({ssid, r.rssi, r.authmode != WIFI_AUTH_OPEN});
  }
  std::sort(out.begin(), out.end(), [](const app::WifiNetwork& a, const app::WifiNetwork& b) { return a.rssi > b.rssi; });
  return out;
}

void WifiNet::onEvent(esp_event_base_t base, int32_t id, void* data) {
  std::lock_guard<std::mutex> lk(mu_);
  if (base == WIFI_EVENT) {
    if (id == WIFI_EVENT_SCAN_DONE) {
      evScanDone_ = true;
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
      auto* ev = static_cast<wifi_event_sta_disconnected_t*>(data);
      evDisconnected_ = true;
      evReason_ = ev ? ev->reason : 0;
      staIp_.clear();
    }
  } else if (base == IP_EVENT) {
    if (id == IP_EVENT_STA_GOT_IP) {
      auto* ev = static_cast<ip_event_got_ip_t*>(data);
      if (sta_ == Sta::Connecting || sta_ == Sta::Connected) {
        sta_ = Sta::Connected;
        stateSinceUs_ = nowUs();
        staIp_ = ipString(ev->ip_info.ip);
        failures_ = 0;
        reconnects_ = 0;
        evDisconnected_ = false;
      }
    } else if (id == IP_EVENT_STA_LOST_IP) {
      staIp_.clear();
    }
  }
}

void WifiNet::loop() {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(250));
    step();
  }
}

// One pass of the manager: decisions under the lock, driver calls outside it.
void WifiNet::step() {
  enum class Act { None, Scan, UserScan, Connect, Reconnect, Disconnect };
  bool reconf = false, disc = false;
  app::WifiConfig cfg;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (!haveCfg_) return;
    if (reconfigure_) {
      reconfigure_ = false;
      reconf = true;
      cfg = cfg_;
      disc = started_ && (sta_ == Sta::Connecting || sta_ == Sta::Connected);
      sta_ = Sta::Off;  // events of the old connection are ignored from here on
      apOn_ = true;
    }
  }
  if (reconf) {
    configure(cfg, disc);
    std::lock_guard<std::mutex> lk(mu_);
    staSsid_.clear();
    staIp_.clear();
    failures_ = 0;
    reconnects_ = 0;
    evScanDone_ = evDisconnected_ = false;
    stateSinceUs_ = nowUs();
  }

  // Hotspot clients: ask the driver (events can be missed when the hotspot restarts).
  int clients = 0;
  wifi_sta_list_t list;
  if (esp_wifi_ap_get_sta_list(&list) == ESP_OK) clients = list.num;

  // Scan results: for the web interface, or ours (pick the best known network and join it).
  bool scanDone, user;
  {
    std::lock_guard<std::mutex> lk(mu_);
    apClients_ = clients;
    scanDone = evScanDone_;
    evScanDone_ = false;
    user = userScan_;
  }
  std::vector<wifi_ap_record_t> recs;
  if (scanDone) {
    recs = takeScanRecords();
    std::lock_guard<std::mutex> lk(mu_);
    if (user || sta_ == Sta::Scanning) lastScan_ = listFrom(recs);
    if (user) userScan_ = false;
  }

  Act act = Act::None;
  wifi_config_t staCfg = {};
  int64_t now = nowUs();
  {
    std::lock_guard<std::mutex> lk(mu_);
    bool wantSta = !cfg_.sta.empty();
    if (scanDone && !user && sta_ == Sta::Scanning) {
      // Our own scan finished: pick the strongest access point of a known network.
      const app::WifiConfig::Net* best = nullptr;
      int bestRssi = -1000;
      uint8_t bestChannel = 0;
      for (const auto& r : recs) {
        std::string ssid(reinterpret_cast<const char*>(r.ssid));
        for (const auto& k : cfg_.sta)
          if (!ssid.empty() && k.ssid == ssid && r.rssi > bestRssi) {
            best = &k;
            bestRssi = r.rssi;
            bestChannel = r.primary;
          }
      }
      if (!best) {
        failures_++;
        waitLocked(failures_ < 4 ? 30 * 1000000LL : 120 * 1000000LL);
      } else {
        std::memcpy(staCfg.sta.ssid, best->ssid.data(), std::min<size_t>(best->ssid.size(), 32));
        std::memcpy(staCfg.sta.password, best->pass.data(), std::min<size_t>(best->pass.size(), 64));
        staCfg.sta.channel = bestChannel;  // known from our scan: no second scan
        staCfg.sta.scan_method = WIFI_FAST_SCAN;
        staCfg.sta.threshold.authmode = best->pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
        staCfg.sta.pmf_cfg.required = false;
        staSsid_ = best->ssid;
        sta_ = Sta::Connecting;
        stateSinceUs_ = now;
        reconnects_ = 0;
        act = Act::Connect;
        ESP_LOGI(TAG, "joining \"%s\" (%d dBm, channel %u)", staSsid_.c_str(), bestRssi, bestChannel);
      }
    }
    if (act == Act::None && evDisconnected_) {
      evDisconnected_ = false;
      if (sta_ == Sta::Connected || sta_ == Sta::Connecting) {
        if (sta_ == Sta::Connected) {
          ESP_LOGW(TAG, "home WiFi lost (reason %d)", evReason_);
          reconnects_ = 0;
        }
        if (reconnects_ < 3) {
          reconnects_++;
          sta_ = Sta::Connecting;
          stateSinceUs_ = now;
          act = Act::Reconnect;
        } else {
          ESP_LOGW(TAG, "could not join \"%s\" (reason %d)", staSsid_.c_str(), evReason_);
          failures_++;
          waitLocked(failures_ < 4 ? 30 * 1000000LL : 120 * 1000000LL);
        }
      }
    }
    // Time limits, whatever else is pending.
    if (act == Act::None) {
      if (sta_ == Sta::Scanning && now - stateSinceUs_ > 15 * 1000000LL) waitLocked(30 * 1000000LL);
      if (sta_ == Sta::Connecting && now - stateSinceUs_ > 25 * 1000000LL) {
        failures_++;
        waitLocked(30 * 1000000LL);
        act = Act::Disconnect;
      }
      if (userScan_ && now - userScanSinceUs_ > 15 * 1000000LL) userScan_ = false;  // lost event
    }
    if (act == Act::None) {
      if (!wantSta) {
        if (sta_ == Sta::Connecting || sta_ == Sta::Connected) act = Act::Disconnect;
        sta_ = Sta::Off;
        forceTry_ = false;
      }
      if (act == Act::None && userScanWanted_ && !userScan_ && sta_ != Sta::Scanning && sta_ != Sta::Connecting) {
        userScanWanted_ = false;
        userScan_ = true;
        userScanSinceUs_ = now;
        act = Act::UserScan;
      } else if (act == Act::None && wantSta && !userScan_ && !userScanWanted_ &&
                 (sta_ == Sta::Off || sta_ == Sta::Waiting) &&
                 (forceTry_ || (now >= nextTryUs_ && apClients_ == 0))) {
        forceTry_ = false;
        sta_ = Sta::Scanning;
        stateSinceUs_ = now;
        act = Act::Scan;
      }
    }
  }

  switch (act) {
    case Act::Scan:
    case Act::UserScan: {
      wifi_scan_config_t sc = {};
      sc.show_hidden = false;
      sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
      sc.scan_time.active.min = 60;
      sc.scan_time.active.max = 150;
      esp_err_t e = esp_wifi_scan_start(&sc, false);
      if (e != ESP_OK) {
        ESP_LOGW(TAG, "scan: %s", esp_err_to_name(e));
        std::lock_guard<std::mutex> lk(mu_);
        if (act == Act::UserScan) userScan_ = false;
        else if (sta_ == Sta::Scanning) waitLocked(10 * 1000000LL);
      }
      break;
    }
    case Act::Connect:
      esp_wifi_set_config(WIFI_IF_STA, &staCfg);
      if (esp_wifi_connect() != ESP_OK) {
        std::lock_guard<std::mutex> lk(mu_);
        failures_++;
        waitLocked(30 * 1000000LL);
      }
      break;
    case Act::Reconnect:
      esp_wifi_connect();
      break;
    case Act::Disconnect:
      esp_wifi_disconnect();
      break;
    case Act::None:
      break;
  }

  // Hotspot off while home WiFi works (only if the user chose so), back on when home WiFi is gone.
  bool apOff = false, apOnAgain = false;
  {
    std::lock_guard<std::mutex> lk(mu_);
    bool staUp = sta_ == Sta::Connected && !staIp_.empty();
    if (!cfg_.apAlways && apOn_ && staUp && apClients_ == 0 && now - stateSinceUs_ > 15 * 1000000LL) {
      apOff = true;
      apOn_ = false;
    } else if (!apOn_ && (cfg_.apAlways || (!staUp && now - stateSinceUs_ > 20 * 1000000LL))) {
      apOnAgain = true;
      apOn_ = true;
    }
  }
  if (apOff && esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) ESP_LOGI(TAG, "hotspot off (home WiFi is up)");
  if (apOnAgain && esp_wifi_set_mode(WIFI_MODE_APSTA) == ESP_OK) ESP_LOGI(TAG, "hotspot on");

  bool connected;
  {
    std::lock_guard<std::mutex> lk(mu_);
    connected = sta_ == Sta::Connected;
  }
  if (connected) {
    wifi_ap_record_t info;
    if (esp_wifi_sta_get_ap_info(&info) == ESP_OK) {
      std::lock_guard<std::mutex> lk(mu_);
      staRssi_ = info.rssi;
    }
  }
}

app::WifiStatus WifiNet::status() {
  app::WifiStatus s;
  if (apIf_) {
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(apIf_, &ip) == ESP_OK) s.apIp = ipString(ip.ip);
  }
  std::lock_guard<std::mutex> lk(mu_);
  s.apOn = apOn_;
  s.apSsid = cfg_.apSsid;
  s.apClients = apClients_;
  s.staConnected = sta_ == Sta::Connected && !staIp_.empty();
  if (s.staConnected) {
    s.staSsid = staSsid_;
    s.staIp = staIp_;
    s.staRssi = staRssi_;
  }
  s.mode = apOn_ ? (s.staConnected ? "ap+sta" : "ap") : "sta";
  return s;
}

std::vector<app::WifiNetwork> WifiNet::scan(bool start, bool& scanning) {
  std::lock_guard<std::mutex> lk(mu_);
  if (start && !userScan_) userScanWanted_ = true;  // the manager task starts it (within 0.25 s)
  scanning = userScan_ || userScanWanted_;
  return lastScan_;
}

bool WifiNet::ntpTime(int64_t& unixUs) {
  if (!gNtpSynced.load()) return false;
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  unixUs = static_cast<int64_t>(tv.tv_sec) * 1000000LL + tv.tv_usec;
  return true;
}

}  // namespace

Network* makeNetwork() {
  static WifiNet net;
  return &net;
}

}  // namespace dob::esp32
