// QEMU build only: the emulated OpenCores Ethernet MAC (QEMU has no WiFi). Plain C because the IDF
// configuration macros use C designated initialisers.
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_log.h"
#include "esp_netif.h"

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
  esp_netif_attach(netif, esp_eth_new_netif_glue(handle));
  esp_eth_start(handle);
  return netif;
}
