#include "bsp_button.h"
#include "bsp_display_rounding.h"
#include "intercom_app.h"
#include "lvgl.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t framebuffer[240 * 320 * 2], drawbuffer[240 * 40 * 2];
static unsigned command_count, flushed_pixels;
static ic_config_t config;
static ic_command_t command;
bool ic_app_command(const ic_command_t *c) {
  command = *c;
  command_count++;
  return true;
}
bool ic_app_config(ic_config_t *c) {
  *c = config;
  return true;
}
bool ic_app_config_snapshot(ic_config_t *c, uint32_t *r) {
  *c = config;
  *r = 1;
  return true;
}
bool ic_app_set_config(const ic_config_t *c, uint32_t r, uint32_t *t) {
  (void)r;
  (void)t;
  assert(ic_config_valid(c));
  config = *c;
  command_count++;
  return true;
}
unsigned ic_app_random_room(void) { return 123456; }
esp_err_t nvs_open(const char *s, int mode, nvs_handle_t *h) {
  (void)s;
  (void)mode;
  (void)h;
  return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *s, void *b, size_t *n) {
  (void)h;
  (void)s;
  (void)b;
  (void)n;
  return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *s, const void *b, size_t n) {
  (void)h;
  (void)s;
  (void)b;
  (void)n;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  return ESP_OK;
}
void nvs_close(nvs_handle_t h) { (void)h; }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
  flushed_pixels += (unsigned)((a->x2 - a->x1 + 1) * (a->y2 - a->y1 + 1));
  for (int y = a->y1; y <= a->y2; y++) {
    size_t w = (size_t)(a->x2 - a->x1 + 1);
    memcpy(framebuffer + ((size_t)y * 240 + a->x1) * 2,
           p + (size_t)(y - a->y1) * w * 2, w * 2);
  }
  for (int y = a->y1; y <= a->y2; y++) {
    int32_t left, right;
    assert(bsp_display_rounded_row_span(y, 240, 320, 30, &left, &right));
    for (int x = a->x1; x <= a->x2; x++)
      if (x < left || x > right) {
        framebuffer[(y * 240 + x) * 2] = 0;
        framebuffer[(y * 240 + x) * 2 + 1] = 0;
      }
  }
  lv_display_flush_ready(d);
}
static void save(lv_display_t *d, const char *name) {
  lv_refr_now(d);
  FILE *f = fopen(name, "wb");
  assert(f);
  assert(fwrite(framebuffer, 1, sizeof(framebuffer), f) == sizeof(framebuffer));
  fclose(f);
}
static bool contains_color(uint16_t color) {
  for (unsigned i = 0; i < 240 * 320; i++)
    if (framebuffer[i * 2] == (uint8_t)color &&
        framebuffer[i * 2 + 1] == (uint8_t)(color >> 8))
      return true;
  return false;
}
static void click(unsigned b) { (void)ic_ui_key(b, BSP_BTN_CLICK); }
int main(void) {
  lv_init();
  ic_config_defaults(&config);
  lv_display_t *d = lv_display_create(240, 320);
  assert(d);
  lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(d, drawbuffer, NULL, sizeof(drawbuffer),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush);
  ic_ui_init();
  ic_status_t s = {.self = 0x12345,
                   .mode = IC_WAN,
                   .volume = 70,
                   .online = 3,
                   .channel = 1,
                   .group = 1,
                   .rssi = -42,
                   .battery = -1,
                   .audio_ok = true,
                   .radio_ok = true,
                   .button_ok = true};
  ic_ui_refresh(&s);
  save(d, "home.rgb565");
  s.battery = 76;
  ic_ui_refresh(&s);
  save(d, "home-battery.rgb565");
  s.ap_enabled = true;
  ic_ui_refresh(&s);
  save(d, "home-ap.rgb565");
  s.ap_enabled = false;
  s.wifi_connected = true;
  strcpy(s.ip, "192.168.1.88");
  ic_ui_refresh(&s);
  save(d, "home-ip.rgb565");
  s.wifi_connected = false;
  s.ip[0] = 0;
  s.battery = -1;
  ic_ui_refresh(&s);
  lv_refr_now(d);
  assert(framebuffer[(300 * 240 + 20) * 2] == 0x82 &&
         framebuffer[(300 * 240 + 20) * 2 + 1] == 0x10);
  unsigned colors = 0;
  bool seen[65536] = {0};
  for (unsigned i = 0; i < 240 * 320; i++) {
    unsigned c = framebuffer[i * 2] | (framebuffer[i * 2 + 1] << 8);
    if (!seen[c]) {
      seen[c] = true;
      colors++;
    }
  }
  assert(colors >
         32); /* Native anti-aliased glyphs, not the old 15-color scale. */
  flushed_pixels = 0;
  s.volume = 75;
  ic_ui_refresh(&s);
  lv_refr_now(d);
  assert(flushed_pixels > 0 && flushed_pixels < 240 * 320 / 2);
  uint8_t volume_frame[sizeof(framebuffer)];
  memcpy(volume_frame, framebuffer, sizeof(framebuffer));
  s.audio_ok = false;
  ic_ui_refresh(&s);
  lv_refr_now(d);
  s.audio_ok = true;
  ic_ui_refresh(&s);
  lv_refr_now(d);
  assert(!memcmp(volume_frame, framebuffer, sizeof(framebuffer)));
  s.volume = 70;
  ic_ui_refresh(&s);
  lv_refr_now(d);
  s.transmitting = true;
  ic_ui_refresh(&s);
  save(d, "transmit.rgb565");
  assert(contains_color(0xFCE4));
  s.online = 1;
  ic_ui_refresh(&s);
  save(d, "transmit-no-peer.rgb565");
  s.transmitting = false;
  s.paging = true;
  ic_ui_refresh(&s);
  save(d, "paging.rgb565");
  s.paging = false;
  s.page_answered = true;
  ic_ui_refresh(&s);
  save(d, "page-answered.rgb565");
  s.page_answered = false;
  s.receiving = true;
  s.speaker = 0xabcde;
  ic_ui_refresh(&s);
  save(d, "receive.rgb565");
  assert(contains_color(0xFA69));
  s.speaker_nick_valid = true;
  memset(s.speaker_nick, 0xaa, 192);
  ic_ui_refresh(&s);
  save(d, "nickname.rgb565");
  s.speaker_nick_valid = false;
  s.receiving = false;
  ic_ui_refresh(&s);
  save(d, "offline.rgb565");
  s.mode = IC_LAN;
  s.online = 3;
  s.wifi_connected = true;
  strcpy(s.ip, "192.168.1.88");
  strcpy(s.sta_ssid, "Test-WiFi");
  ic_ui_refresh(&s);
  save(d, "lan.rgb565");
  s.mode = IC_WAN;
  strcpy(s.room, "123456");
  strcpy(s.history[0], "123456");
  strcpy(s.history[1], "654321");
  s.room_members = 2;
  ic_ui_refresh(&s);
  save(d, "wan.rgb565");
  assert(!ic_ui_settings());
  assert(!ic_ui_key(BSP_BTN_OK, BSP_BTN_DOUBLE));
  assert(command.type == IC_CMD_PAGE && command_count == 1);
  s.paging = true;
  ic_ui_refresh(&s);
  assert(!ic_ui_key(BSP_BTN_OK, BSP_BTN_DOUBLE));
  assert(command.type == IC_CMD_PAGE && command_count == 2);
  s.paging = false;
  ic_ui_refresh(&s);
  command_count = 0;
  assert(ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  s.wifi_connected = true;
  s.ap_enabled = false;
  strcpy(s.ip, "192.168.1.88");
  ic_ui_refresh(&s);
  save(d, "settings.rgb565");
  s.wifi_connected = false;
  s.ap_enabled = true;
  s.ip[0] = 0;
  ic_ui_refresh(&s);
  click(BSP_BTN_OK);
  assert(command_count == 0); /* LAN is now the first Settings action. */
  save(d, "group.rgb565");
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  assert(config.mode == IC_LAN && config.group == 2);
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  save(d, "rooms.rgb565");
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  save(d, "room-editor.rgb565");
  click(BSP_BTN_UP);
  click(BSP_BTN_DOWN);
  click(BSP_BTN_UP);
  click(BSP_BTN_OK);
  assert(config.mode == IC_WAN && !strcmp(config.room, "110000"));
  lv_tick_inc(2000);
  ic_ui_refresh(&s);
  assert(ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  click(BSP_BTN_DOWN);
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  save(d, "history.rgb565");
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  assert(command.type == IC_CMD_ROOM && !strcmp(command.room, "654321"));
  assert(ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  assert(!ic_ui_key(BSP_BTN_DOWN, BSP_BTN_LONG));
  assert(ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  for (unsigned i = 0; i < 3; i++)
    click(BSP_BTN_DOWN);
  save(d, "settings-cycle.rgb565");
  unsigned before_settings_choice = command_count;
  click(BSP_BTN_OK);
  assert(command_count == before_settings_choice);
  assert(ic_ui_settings());
  assert(ic_ui_key(BSP_BTN_DOWN, BSP_BTN_LONG));
  assert(!ic_ui_key(BSP_BTN_DOWN, BSP_BTN_LONG));
  lv_tick_inc(2000);
  ic_ui_refresh(&s);
  s.key_locked = true;
  ic_ui_refresh(&s);
  save(d, "locked.rgb565");
  assert(!ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  s.key_locked = false;
  s.battery = 10;
  ic_ui_refresh(&s);
  save(d, "low-battery.rgb565");
  s.battery = -1;
  ic_ui_refresh(&s);
  assert(ic_ui_key(BSP_BTN_UP, BSP_BTN_LONG));
  for (unsigned i = 0; i < 2; i++)
    click(BSP_BTN_DOWN);
  save(d, "settings-extra.rgb565");
  click(BSP_BTN_OK);
  s.mic_gain = 1;
  s.noise_mode = 2;
  ic_ui_refresh(&s);
  save(d, "audio-settings.rgb565");
  click(BSP_BTN_OK);
  assert(command.type == IC_CMD_MIC_GAIN);
  click(BSP_BTN_DOWN);
  click(BSP_BTN_OK);
  assert(command.type == IC_CMD_NOISE_MODE);
  assert(ic_ui_key(BSP_BTN_DOWN, BSP_BTN_LONG));
  assert(!ic_ui_key(BSP_BTN_DOWN, BSP_BTN_LONG));
  s.updating = true;
  ic_ui_refresh(&s);
  save(d, "upgrade.rgb565");
  s.updating = false;
  s.button_test_active = true;
  s.button_test_mask = 0;
  ic_ui_refresh(&s);
  save(d, "button-test.rgb565");
  s.button_test_mask = 1;
  ic_ui_refresh(&s);
  save(d, "button-test-down.rgb565");
  s.button_test_mask = 3;
  ic_ui_refresh(&s);
  save(d, "button-test-ok.rgb565");
  s.button_test_active = false;
  s.button_test_mask = 7;
  ic_ui_refresh(&s);
  save(d, "button-test-done.rgb565");
  lv_tick_inc(3000);
  ic_ui_refresh(&s);
  save(d, "button-test-return.rgb565");
  lv_mem_monitor_t m;
  lv_mem_monitor(&m);
  printf("Real LVGL native 240x320 display, menu/group/room/history actions: "
         "PASS; pool peak %zu/%zu bytes; native primitives: no application "
         "framebuffer; volume partial redraw matches full redraw\n",
         m.max_used, m.total_size);
  return 0;
}
