#pragma once
#include "esp_err.h"
#include "intercom_core.h"
#define IC_CONFIG_VERSION 2
#define IC_UDP_PORT 21370
#define IC_RELAY_HOST "60.21.55.50"
typedef struct {
  char ssid[33], password[65];
} ic_wifi_t;
typedef struct {
  uint32_t version;
  uint8_t mic_gain, noise_mode;
} ic_extras_t;
typedef struct {
  /* relay fields retain the v1 NVS blob layout, never user configuration. */
  uint32_t version;
  uint8_t mode, channel, group, volume, ap_enabled, wifi_count;
  uint16_t screen_seconds, relay_port;
  char ap_ssid[33], ap_password[65], admin_password[25], pin[11];
  char relay_host[64], room[12], history[6][12];
  ic_wifi_t wifi[8];
  char nickname[33];
  uint8_t nick_bitmap[192];
  uint32_t admin_setup_required;
} ic_config_t;
void ic_config_defaults(ic_config_t *cfg);
bool ic_config_valid(const ic_config_t *cfg);
bool ic_config_revision_valid(uint32_t expected, uint32_t actual);
bool ic_config_requires_restart(const ic_config_t *old_cfg,
                                const ic_config_t *new_cfg);
bool ic_config_room_action(ic_config_t *cfg, const char *room, unsigned op);
void ic_config_prepare_admin_security(ic_config_t *cfg,
                                      const uint8_t random[12]);
esp_err_t ic_config_load(ic_config_t *cfg);
esp_err_t ic_config_save(const ic_config_t *cfg);
void ic_extras_defaults(ic_extras_t *extras);
bool ic_extras_valid(const ic_extras_t *extras);
esp_err_t ic_extras_load(ic_extras_t *extras);
esp_err_t ic_extras_save(const ic_extras_t *extras);
