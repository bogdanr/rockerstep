// QEMU build: networking over the emulated Ethernet (slirp gives 10.0.2.15). No WiFi, no captive DNS,
// no internet time (tests set the time like the phone does).
#include <mutex>
#include <string>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "network.h"
#if __has_include("mdns.h")
#include "mdns.h"
#define DOB_HAVE_MDNS 1
#endif

extern "C" esp_netif_t* dob_qemu_eth_start(void);

namespace dob::esp32 {
namespace {

class EthNet : public Network {
 public:
  void begin() override {
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &onIp, this, nullptr));
    netif_ = dob_qemu_eth_start();
#ifdef DOB_HAVE_MDNS
    if (mdns_init() == ESP_OK) {
      mdns_instance_name_set("Telescope (QEMU)");
      mdns_service_add("Rockerstep", "_http", "_tcp", 80, nullptr, 0);
    }
#endif
  }
  void apply(const app::WifiConfig& cfg) override {
    std::lock_guard<std::mutex> lk(mu_);
    cfg_ = cfg;
    if (netif_) esp_netif_set_hostname(netif_, cfg.hostname.empty() ? "rockerstep" : cfg.hostname.c_str());
#ifdef DOB_HAVE_MDNS
    mdns_hostname_set(cfg.hostname.empty() ? "rockerstep" : cfg.hostname.c_str());
#endif
  }
  app::WifiStatus status() override {
    std::lock_guard<std::mutex> lk(mu_);
    app::WifiStatus s;
    s.mode = "eth";
    s.apOn = false;
    s.apSsid = cfg_.apSsid;
    s.staConnected = !ip_.empty();
    s.staSsid = "Ethernet (QEMU)";
    s.staIp = ip_;
    return s;
  }
  // No WiFi in QEMU: a scan "takes" 1.5 s like in the simulator, so the web interface's polling is exercised.
  std::vector<app::WifiNetwork> scan(bool start, bool& scanning) override {
    int64_t now = esp_timer_get_time();
    std::lock_guard<std::mutex> lk(mu_);
    if (scanStartUs_ >= 0 && now - scanStartUs_ >= 1500000) {
      scanStartUs_ = -1;
      scanned_ = true;
    }
    if (start && scanStartUs_ < 0) scanStartUs_ = now;
    scanning = scanStartUs_ >= 0;
    if (!scanned_) return {};
    return {{"HomeNetwork", -48, true}, {"Neighbour", -77, true}, {"Cafe guest", -85, false}};
  }
  bool ntpTime(int64_t&) override { return false; }
  uint32_t captiveIpv4() const override { return 0; }

 private:
  static void onIp(void* arg, esp_event_base_t, int32_t, void* data) {
    auto* self = static_cast<EthNet*>(arg);
    auto* ev = static_cast<ip_event_got_ip_t*>(data);
    char buf[16];
    std::snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ev->ip_info.ip));
    std::lock_guard<std::mutex> lk(self->mu_);
    self->ip_ = buf;
    ESP_LOGI("eth", "address %s", buf);
  }
  std::mutex mu_;
  app::WifiConfig cfg_;
  esp_netif_t* netif_ = nullptr;
  std::string ip_;
  int64_t scanStartUs_ = -1;
  bool scanned_ = false;
};

}  // namespace

Network* makeNetwork() {
  static EthNet net;
  return &net;
}

}  // namespace dob::esp32
