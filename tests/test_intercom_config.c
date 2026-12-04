#include "intercom_config.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static ic_config_t stored;
static uint8_t stored_extras[44];
static size_t extras_size;
static bool extras_present;
static size_t blob_size = sizeof(stored);
static size_t saved_blob_size;
static int commits;
static esp_err_t open_error, commit_error;
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *h) {
  assert(!strcmp(name, "passport_ic"));
  (void)mode;
  *h = 1;
  return open_error;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *n) {
  (void)h;
  if (!strcmp(key, "extras")) {
    if (!extras_present)
      return ESP_ERR_NVS_NOT_FOUND;
    if (out) {
      assert(*n >= extras_size);
      memcpy(out, stored_extras, extras_size);
    }
    *n = extras_size;
    return ESP_OK;
  }
  assert(!strcmp(key, "config"));
  if (!out) {
    *n = blob_size;
    return ESP_OK;
  }
  assert(*n >= blob_size);
  memcpy(out, &stored, blob_size);
  *n = blob_size;
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *in,
                       size_t n) {
  (void)h;
  if (!strcmp(key, "extras")) {
    assert(n <= sizeof(stored_extras));
    memcpy(stored_extras, in, n);
    extras_size = n;
    extras_present = true;
    return ESP_OK;
  }
  assert(!strcmp(key, "config") && n == sizeof(stored));
  stored = *(const ic_config_t *)in;
  saved_blob_size = n;
  blob_size = n;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  commits++;
  return commit_error;
}
void nvs_close(nvs_handle_t h) { (void)h; }
int main(void) {
  ic_extras_t extras;
  ic_extras_defaults(&extras);
  assert(ic_extras_valid(&extras) && extras.mic_gain == 0 &&
         extras.noise_mode == 1);
  assert(ic_extras_load(&extras) == ESP_OK && extras.mic_gain == 0);
  /* Migrate the prior 44-byte extras blob, retaining only audio preferences. */
  struct {
    uint32_t version;
    uint8_t gain, noise;
    char favorites[3][12];
  } old = {0};
  old.version = 1;
  old.gain = 2;
  old.noise = 2;
  strcpy(old.favorites[0], "123456");
  assert(sizeof(old) == sizeof(stored_extras));
  memcpy(stored_extras, &old, sizeof(old));
  extras_size = sizeof(old);
  extras_present = true;
  assert(ic_extras_load(&extras) == ESP_OK && extras.version == 2 &&
         extras.mic_gain == 2 && extras.noise_mode == 2);
  extras.mic_gain = 2;
  extras.noise_mode = 2;
  assert(ic_extras_save(&extras) == ESP_OK);
  assert(extras_size == sizeof(extras));
  ic_extras_defaults(&extras);
  assert(ic_extras_load(&extras) == ESP_OK && extras.mic_gain == 2 &&
         extras.noise_mode == 2);
  extras.noise_mode = 3;
  assert(!ic_extras_valid(&extras));
  ic_extras_defaults(&extras);
  ic_config_t c;
  ic_config_defaults(&c);
  assert(c.relay_port == 21370 && !strcmp(c.relay_host, "60.21.55.50") &&
         c.mode == IC_WAN && ic_config_valid(&c));
  ic_config_t unsupported = c;
  unsupported.mode = IC_DIRECT;
  assert(!ic_config_valid(&unsupported));
  assert(ic_config_revision_valid(1, 1));
  assert(!ic_config_revision_valid(1, 2));
  assert(ic_config_revision_valid(UINT32_MAX, UINT32_MAX));
  assert(!ic_config_revision_valid(UINT32_MAX, 0));
  ic_config_t edited = c;
  strcpy(edited.nickname, "new-nickname");
  edited.screen_seconds = 0;
  edited.volume = 55;
  strcpy(edited.admin_password, "management");
  assert(!ic_config_requires_restart(&c, &edited));
  ic_config_t setup = c;
  const uint8_t deterministic_random[12] = {0, 1, 2, 3, 4, 5,
                                             6, 7, 8, 9, 10, 11};
  ic_config_prepare_admin_security(&setup, deterministic_random);
  assert(!strcmp(setup.admin_password, "ABCDEFGHJKLM"));
  for (unsigned i = 0; i < 12; i++)
    assert(setup.admin_password[i] != 'I' && setup.admin_password[i] != 'O' &&
           setup.admin_password[i] != '0' && setup.admin_password[i] != '1');
  assert(!setup.admin_setup_required &&
         !setup.ap_password[0] && ic_config_valid(&setup));
  ic_config_t legacy_admin = c;
  strcpy(legacy_admin.ap_password, "old-hotspot");
  strcpy(legacy_admin.admin_password, "separate-admin");
  ic_config_prepare_admin_security(&legacy_admin, deterministic_random);
  assert(!legacy_admin.admin_setup_required &&
         !strcmp(legacy_admin.admin_password, "separate-admin") &&
         !strcmp(legacy_admin.ap_password, "old-hotspot"));
  legacy_admin.admin_setup_required = 1;
  ic_config_prepare_admin_security(&legacy_admin, deterministic_random);
  assert(!legacy_admin.admin_setup_required &&
         !strcmp(legacy_admin.admin_password, "old-hotspot"));
  struct {
    uint32_t version;
    uint8_t mode, channel, group, volume, ap_enabled, wifi_count;
    uint16_t screen_seconds, relay_port;
    char ap_ssid[33], ap_password[65], admin_password[25], pin[11];
    char relay_host[64], room[12], history[6][12];
    ic_wifi_t wifi[8];
    char nickname[33];
    uint8_t nick_bitmap[192];
  } version1 = {0};
  version1.version = 1;
  version1.channel = version1.group = version1.volume = 1;
  version1.screen_seconds = 30;
  version1.relay_port = IC_UDP_PORT;
  strcpy(version1.relay_host, IC_RELAY_HOST);
  strcpy(version1.room, "112233");
  strcpy(version1.wifi[0].ssid, "legacy-network");
  strcpy(version1.wifi[0].password, "12345678");
  version1.wifi_count = 1;
  memcpy(&stored, &version1, sizeof(version1));
  blob_size = sizeof(version1);
  assert(ic_config_load(&c) == ESP_OK && c.version == IC_CONFIG_VERSION &&
         !c.admin_setup_required && c.mode == IC_WAN &&
         !strcmp(c.room, "112233") &&
         !strcmp(c.wifi[0].ssid, "legacy-network"));
  assert(saved_blob_size == sizeof(ic_config_t) && commits == 2);
  ic_config_defaults(&stored);
  stored.ap_enabled = 1;
  strcpy(stored.ap_password, "OLDTOKEN12345678");
  strcpy(stored.admin_password, "OLDTOKEN12345678");
  stored.admin_setup_required = 1;
  blob_size = sizeof(stored);
  assert(ic_config_load(&c) == ESP_OK && !c.admin_setup_required &&
         !strcmp(c.ap_password, "OLDTOKEN12345678") &&
         !strcmp(c.admin_password, c.ap_password));
  assert(stored.admin_setup_required == 0 && commits == 3);
  edited.channel = 2;
  assert(ic_config_requires_restart(&c, &edited));
  edited.channel = c.channel;
  edited.mode = IC_WAN;
  assert(ic_config_requires_restart(&c, &edited));
  edited.mode = c.mode;
  edited.wifi_count = 1;
  strcpy(edited.wifi[0].ssid, "changed-network");
  assert(ic_config_requires_restart(&c, &edited));
  /* Original UI supports saving rooms before selecting WAN; offline leave
   * clears it. */
  edited = c;
  assert(ic_config_room_action(&edited, "123456", 2));
  assert(edited.mode == IC_WAN && !strcmp(edited.room, "123456") &&
         !strcmp(edited.history[0], "123456"));
  assert(ic_config_room_action(&edited, "654321", 1) &&
         !strcmp(edited.history[0], "654321"));
  assert(!ic_config_room_action(&edited, "bad", 1) &&
         !strcmp(edited.room, "654321"));
  assert(ic_config_room_action(&edited, "654321", 3) && !edited.room[0] &&
         !strcmp(edited.history[0], "654321"));
  stored = c;
  stored.mode = IC_WAN;
  stored.wifi_count = 1;
  strcpy(stored.wifi[0].ssid, "saved-network");
  strcpy(stored.wifi[0].password, "12345678");
  strcpy(stored.room, "123456");
  strcpy(stored.history[0], "123456");
  strcpy(stored.relay_host, "42.86.206.197");
  stored.relay_port = 9999;
  assert(ic_config_load(&c) == ESP_OK && c.relay_port == 21370 &&
         !strcmp(c.relay_host, IC_RELAY_HOST));
  assert(c.mode == IC_WAN && !strcmp(c.room, "123456") &&
         !strcmp(c.history[0], "123456"));
  assert(c.wifi_count == 1 && !strcmp(c.wifi[0].password, "12345678"));
  assert(commits == 3); /* Includes v1 and one-time-state migrations. */
  assert(ic_config_save(&c) == ESP_OK && commits == 4);
  c.relay_port = 9999;
  assert(ic_config_save(&c) == ESP_ERR_INVALID_ARG && commits == 4);
  c.relay_port = 21370;
  strcpy(c.relay_host, "42.86.206.197");
  assert(ic_config_save(&c) == ESP_ERR_INVALID_ARG && commits == 4);
  /* Invalid stored endpoint bytes are ignored, unrelated corruption is
   * rejected. */
  memset(stored.relay_host, 'x', sizeof(stored.relay_host));
  stored.relay_port = 0;
  assert(ic_config_load(&c) == ESP_OK && ic_config_valid(&c));
  stored.mode = IC_DIRECT;
  int old_commits = commits;
  assert(ic_config_load(&c) == ESP_OK && c.mode == IC_WAN &&
         stored.mode == IC_WAN && commits == old_commits + 1);
  stored.volume = 255;
  assert(ic_config_load(&c) == ESP_ERR_INVALID_STATE && c.volume == 70);
  stored.volume = 70;
  blob_size--;
  assert(ic_config_load(&c) == ESP_ERR_INVALID_STATE);
  blob_size = sizeof(stored);
  open_error = ESP_ERR_NVS_NOT_FOUND;
  assert(ic_config_load(&c) == ESP_OK && ic_config_valid(&c));
  open_error = ESP_FAIL;
  assert(ic_config_load(&c) == ESP_FAIL && ic_config_valid(&c));
  open_error = ESP_OK;
  commit_error = ESP_FAIL;
  assert(ic_config_save(&c) == ESP_FAIL);
  puts("Fixed relay, legacy NVS migration, preserved settings and failure "
       "paths: PASS");
  return 0;
}
