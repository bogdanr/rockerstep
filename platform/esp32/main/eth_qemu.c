// QEMU build only: the emulated OpenCores Ethernet MAC (QEMU has no WiFi). Plain C because the IDF
// configuration macros use C designated initialisers.
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "soc/soc.h"
#include "soc/timer_group_reg.h"

static esp_eth_handle_t s_handle = NULL;
static esp_eth_netif_glue_handle_t s_glue = NULL;
static esp_eth_mac_t* s_mac = NULL;
static esp_eth_phy_t* s_phy = NULL;

// esp_restart() resets the CPUs, but QEMU keeps the OpenCores MAC's interrupt routing and pending state, so
// the next boot jumps through a stale interrupt while it sets up its timers. Take the driver down
// completely (deleting the MAC frees its interrupt). WiFi registers the same kind of handler
// (esp_wifi_stop) on the board.
// QEMU also does not reset the timer groups on esp_restart() (the real chip does: DPORT_TIMERS_RST in
// esp_restart_noos), so a pending esp_timer alarm (TG0 LACT) fires into the next boot before its handler
// exists. Stop that timer and clear its interrupt as the very last step (what esp_timer_impl_deinit does).
static void dob_eth_shutdown(void) {
  if (s_handle) {
    esp_eth_stop(s_handle);
    if (s_glue) esp_eth_del_netif_glue(s_glue);
    if (esp_eth_driver_uninstall(s_handle) == ESP_OK) {
      s_mac->del(s_mac);
      s_phy->del(s_phy);
    }
    s_handle = NULL;
  }
  REG_WRITE(TIMG_LACTCONFIG_REG(0), 0);
  REG_CLR_BIT(TIMG_INT_ENA_TIMERS_REG(0), TIMG_LACT_INT_ENA);
  REG_WRITE(TIMG_INT_CLR_TIMERS_REG(0), TIMG_LACT_INT_CLR);
}

esp_netif_t* dob_qemu_eth_start(void) {
  esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
  esp_netif_t* netif = esp_netif_new(&cfg);
  eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
  phy_config.autonego_timeout_ms = 100;
  esp_eth_mac_t* mac = esp_eth_mac_new_openeth(&mac_config);
  esp_eth_phy_t* phy = esp_eth_phy_new_generic(&phy_config);
  if (!mac || !phy) {
    ESP_LOGE("eth", "OpenETH not available");
    return NULL;
  }
  esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
  esp_eth_handle_t handle = NULL;
  if (esp_eth_driver_install(&eth_config, &handle) != ESP_OK) {
    ESP_LOGE("eth", "driver install failed");
    return NULL;
  }
  s_glue = esp_eth_new_netif_glue(handle);
  esp_netif_attach(netif, s_glue);
  esp_eth_start(handle);
  s_handle = handle;
  s_mac = mac;
  s_phy = phy;
  esp_register_shutdown_handler(dob_eth_shutdown);
  return netif;
}
