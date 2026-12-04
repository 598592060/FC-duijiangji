#include "intercom_config.h"
#include "nvs.h"
#include <stddef.h>
#include <string.h>

static void fixed_endpoint(ic_config_t *c) {
  c->relay_port = IC_UDP_PORT;
  memset(c->relay_host, 0, sizeof(c->relay_host));
  strcpy(c->relay_host, IC_RELAY_HOST);
}
void ic_config_defaults(ic_config_t *c) {
  memset(c, 0, sizeof(*c));
  c->version = IC_CONFIG_VERSION;
  c->mode = IC_WAN;
  c->channel = 1;
  c->group = 1;
  c->volume = 70;
  c->screen_seconds = 30;
  fixed_endpoint(c);
}
bool ic_config_valid(const ic_config_t *c) {
  if (!c || c->version != IC_CONFIG_VERSION || c->mode < IC_LAN ||
      c->mode > IC_WAN || !c->channel ||
      c->channel > 13 || c->group > 7 || c->volume > 100 || c->ap_enabled > 1 ||
      c->wifi_count > 8 || c->relay_port != IC_UDP_PORT ||
      c->admin_setup_required > 1 ||
      (c->screen_seconds && (c->screen_seconds < 5 || c->screen_seconds > 300)))
    return false;
  if (!memchr(c->pin, 0, sizeof(c->pin)) || !ic_valid_pin(c->pin) ||
      !memchr(c->room, 0, sizeof(c->room)) ||
      (c->room[0] && !ic_valid_room(c->room)))
    return false;
  if (!memchr(c->ap_ssid, 0, sizeof(c->ap_ssid)) ||
      !memchr(c->ap_password, 0, sizeof(c->ap_password)) ||
      !memchr(c->admin_password, 0, sizeof(c->admin_password)) ||
      !memchr(c->relay_host, 0, sizeof(c->relay_host)) ||
      !memchr(c->nickname, 0, sizeof(c->nickname)) ||
      strcmp(c->relay_host, IC_RELAY_HOST))
    return false;
  size_t pass = strlen(c->ap_password);
  if (pass && (pass < 8 || pass > 63))
    return false;
  for (unsigned i = 0; i < 8; i++) {
    if (!memchr(c->wifi[i].ssid, 0, 33) || !memchr(c->wifi[i].password, 0, 65))
      return false;
    if (i < c->wifi_count && !c->wifi[i].ssid[0])
      return false;
    pass = strlen(c->wifi[i].password);
    if (pass && (pass < 8 || pass > 63))
      return false;
  }
  for (unsigned i = 0; i < 6; i++)
    if (!memchr(c->history[i], 0, 12) ||
        (c->history[i][0] && !ic_valid_room(c->history[i])))
      return false;
  return true;
}
void ic_config_prepare_admin_security(ic_config_t *c,
                                      const uint8_t random[12]) {
  /* Keep first setup manageable while retaining a protected web interface. */
  static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  if (!c || !random)
    return;
  size_t legacy_length = strlen(c->ap_password);
  if (c->admin_setup_required && legacy_length >= 8 && legacy_length <= 16) {
    memset(c->admin_password, 0, sizeof(c->admin_password));
    memcpy(c->admin_password, c->ap_password, legacy_length + 1);
  }
  if (!c->admin_password[0]) {
    for (unsigned i = 0; i < 12; i++)
      c->admin_password[i] = alphabet[random[i] & 31];
    c->admin_password[12] = 0;
  }
  /* Keep the v2 layout; this field is now only used to migrate old devices. */
  c->admin_setup_required = 0;
}
esp_err_t ic_config_load(ic_config_t *c) {
  ic_config_defaults(c);
  nvs_handle_t h;
  esp_err_t e = nvs_open("passport_ic", NVS_READWRITE, &h);
  if (e == ESP_ERR_NVS_NOT_FOUND)
    return ESP_OK;
  if (e != ESP_OK)
    return e;
  ic_config_t stored;
  size_t n = 0;
  e = nvs_get_blob(h, "config", NULL, &n);
  if (e == ESP_ERR_NVS_NOT_FOUND)
  {
    nvs_close(h);
    return ESP_OK;
  }
  if (e != ESP_OK) {
    nvs_close(h);
    return e;
  }
  if (n > sizeof(stored)) {
    nvs_close(h);
    return ESP_ERR_INVALID_STATE;
  }
  memset(&stored, 0, sizeof(stored));
  size_t capacity = sizeof(stored);
  e = nvs_get_blob(h, "config", &stored, &capacity);
  if (e != ESP_OK) {
    nvs_close(h);
    return e;
  }
  if (capacity != n) {
    nvs_close(h);
    return ESP_ERR_INVALID_STATE;
  }
  if (stored.version == 1) {
    typedef struct {
      uint32_t version;
      uint8_t mode, channel, group, volume, ap_enabled, wifi_count;
      uint16_t screen_seconds, relay_port;
      char ap_ssid[33], ap_password[65], admin_password[25], pin[11];
      char relay_host[64], room[12], history[6][12];
      ic_wifi_t wifi[8];
      char nickname[33];
      uint8_t nick_bitmap[192];
    } ic_config_v1_t;
    _Static_assert(offsetof(ic_config_t, admin_setup_required) >=
                       sizeof(ic_config_v1_t),
                   "v2 security flag must use space after the v1 blob");
    if (n != sizeof(ic_config_v1_t))
      return ESP_ERR_INVALID_STATE;
    /* The v1 fields are an identical prefix, so migrate in place. */
    stored.version = IC_CONFIG_VERSION;
    if (stored.mode == IC_DIRECT)
      stored.mode = IC_WAN;
    stored.admin_setup_required = 0;
    fixed_endpoint(&stored);
    if (!ic_config_valid(&stored))
      return ESP_ERR_INVALID_STATE;
    e = nvs_set_blob(h, "config", &stored, sizeof(stored));
    if (e == ESP_OK)
      e = nvs_commit(h);
    if (e != ESP_OK)
    {
      nvs_close(h);
      return e;
    }
  } else if (n != sizeof(stored) || stored.version != IC_CONFIG_VERSION)
  {
    nvs_close(h);
    return ESP_ERR_INVALID_STATE;
  }
  /* Preserve Wi-Fi, room and all other settings while migrating Direct to
   * WAN and ignoring old endpoints. */
  bool needs_save = false;
  if (stored.mode == IC_DIRECT) {
    stored.mode = IC_WAN;
    needs_save = true;
  }
  fixed_endpoint(&stored);
  if (stored.admin_setup_required) {
    size_t ap_length = strlen(stored.ap_password);
    if (ap_length >= 8 && ap_length <= 16) {
      memset(stored.admin_password, 0, sizeof(stored.admin_password));
      memcpy(stored.admin_password, stored.ap_password, ap_length + 1);
    }
    stored.admin_setup_required = 0;
    needs_save = true;
  }
  if (needs_save) {
    e = nvs_set_blob(h, "config", &stored, sizeof(stored));
    if (e == ESP_OK)
      e = nvs_commit(h);
    if (e != ESP_OK) {
      nvs_close(h);
      return e;
    }
  }
  nvs_close(h);
  if (!ic_config_valid(&stored))
    return ESP_ERR_INVALID_STATE;
  *c = stored;
  return ESP_OK;
}
bool ic_config_revision_valid(uint32_t expected, uint32_t actual) {
  return expected == actual;
}
bool ic_config_requires_restart(const ic_config_t *a, const ic_config_t *b) {
  return a->mode != b->mode || a->channel != b->channel ||
         a->group != b->group || a->ap_enabled != b->ap_enabled ||
         strcmp(a->ap_ssid, b->ap_ssid) ||
         strcmp(a->ap_password, b->ap_password) || strcmp(a->pin, b->pin) ||
         a->wifi_count != b->wifi_count ||
         memcmp(a->wifi, b->wifi, sizeof(a->wifi)) || strcmp(a->room, b->room);
}
bool ic_config_room_action(ic_config_t *c, const char *room, unsigned op) {
  if (op < 1 || op > 3 || !ic_valid_room(room))
    return false;
  if (op == 3)
    c->room[0] = 0;
  else {
    memset(c->room, 0, sizeof(c->room));
    strcpy(c->room, room);
    ic_room_history_add(c->history, room);
  }
  return true;
}
esp_err_t ic_config_save(const ic_config_t *c) {
  if (!ic_config_valid(c))
    return ESP_ERR_INVALID_ARG;
  nvs_handle_t h;
  esp_err_t e = nvs_open("passport_ic", NVS_READWRITE, &h);
  if (e != ESP_OK)
    return e;
  e = nvs_set_blob(h, "config", c, sizeof(*c));
  if (e == ESP_OK)
    e = nvs_commit(h);
  nvs_close(h);
  return e;
}
void ic_extras_defaults(ic_extras_t *e) {
  memset(e, 0, sizeof(*e));
  e->version = 2;
  e->mic_gain = 0;
  e->noise_mode = 1;
}
bool ic_extras_valid(const ic_extras_t *e) {
  return e && e->version == 2 && e->mic_gain <= 2 && e->noise_mode <= 2;
}
esp_err_t ic_extras_load(ic_extras_t *e) {
  ic_extras_defaults(e);
  nvs_handle_t h;
  esp_err_t err = nvs_open("passport_ic", NVS_READONLY, &h);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return ESP_OK;
  if (err != ESP_OK)
    return err;
  size_t size = 0;
  err = nvs_get_blob(h, "extras", NULL, &size);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(h);
    return ESP_OK;
  }
  if (err != ESP_OK) {
    nvs_close(h);
    return err;
  }
  if (size == sizeof(*e)) {
    ic_extras_t saved;
    err = nvs_get_blob(h, "extras", &saved, &size);
    nvs_close(h);
    if (err != ESP_OK)
      return err;
    if (!ic_extras_valid(&saved))
      return ESP_ERR_INVALID_STATE;
    *e = saved;
    return ESP_OK;
  }
  /* v1 extras included three favorite-room slots. Read only its audio fields.
   */
  typedef struct {
    uint32_t version;
    uint8_t mic_gain, noise_mode;
    char unused_rooms[3][12];
  } legacy_extras_t;
  if (size != sizeof(legacy_extras_t)) {
    nvs_close(h);
    return ESP_ERR_INVALID_STATE;
  }
  legacy_extras_t legacy;
  err = nvs_get_blob(h, "extras", &legacy, &size);
  nvs_close(h);
  if (err != ESP_OK)
    return err;
  if (legacy.version != 1 || legacy.mic_gain > 2 || legacy.noise_mode > 2)
    return ESP_ERR_INVALID_STATE;
  e->mic_gain = legacy.mic_gain;
  e->noise_mode = legacy.noise_mode;
  return ESP_OK;
}
esp_err_t ic_extras_save(const ic_extras_t *e) {
  if (!ic_extras_valid(e))
    return ESP_ERR_INVALID_ARG;
  nvs_handle_t h;
  esp_err_t err = nvs_open("passport_ic", NVS_READWRITE, &h);
  if (err != ESP_OK)
    return err;
  err = nvs_set_blob(h, "extras", e, sizeof(*e));
  if (err == ESP_OK)
    err = nvs_commit(h);
  nvs_close(h);
  return err;
}
