#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "intercom_app.h"
#include "intercom_net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t web_start[] asm("_binary_intercom_web_html_start");
extern const uint8_t web_end[] asm("_binary_intercom_web_html_end");
static const char *TAG = "ic_web";
static esp_err_t busy_response(httpd_req_t *r, const char *text) {
  httpd_resp_set_status(r, "503 Service Unavailable");
  return httpd_resp_send(r, text, HTTPD_RESP_USE_STRLEN);
}
static bool authorize(httpd_req_t *r, ic_config_t *c, uint32_t *revision) {
  if (!ic_app_config_snapshot(c, revision)) {
    busy_response(r, "Busy");
    return false;
  }
  char origin[128], host[80], expected[96];
  if (httpd_req_get_hdr_value_len(r, "Origin")) {
    if (httpd_req_get_hdr_value_str(r, "Origin", origin, sizeof(origin)) !=
            ESP_OK ||
        httpd_req_get_hdr_value_str(r, "Host", host, sizeof(host)) != ESP_OK) {
      httpd_resp_send_err(r, HTTPD_403_FORBIDDEN, "Origin rejected");
      return false;
    }
    snprintf(expected, sizeof(expected), "http://%s", host);
    if (strcmp(origin, expected)) {
      httpd_resp_send_err(r, HTTPD_403_FORBIDDEN, "Origin rejected");
      return false;
    }
  }
  return true;
}
static esp_err_t json_response(httpd_req_t *r, cJSON *j) {
  if (!j)
    return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
  char *text = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (!text)
    return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  esp_err_t e = httpd_resp_send(r, text, HTTPD_RESP_USE_STRLEN);
  free(text);
  return e;
}
static cJSON *body(httpd_req_t *r) {
  char type[48];
  if (httpd_req_get_hdr_value_str(r, "Content-Type", type, sizeof(type)) !=
          ESP_OK ||
      strncmp(type, "application/json", 16) || r->content_len <= 0 ||
      r->content_len > 4096) {
    httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                        "Expected JSON up to 4096 bytes");
    return NULL;
  }
  char *buffer = malloc(r->content_len + 1);
  if (!buffer) {
    httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "No memory");
    return NULL;
  }
  size_t done = 0;
  while (done < r->content_len) {
    int n = httpd_req_recv(r, buffer + done, r->content_len - done);
    if (n <= 0) {
      free(buffer);
      httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Incomplete request");
      return NULL;
    }
    done += (size_t)n;
  }
  buffer[done] = 0;
  cJSON *j = cJSON_ParseWithLengthOpts(buffer, done + 1, NULL, true);
  free(buffer);
  if (!cJSON_IsObject(j)) {
    cJSON_Delete(j);
    httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Invalid JSON object");
    return NULL;
  }
  return j;
}
static esp_err_t root(httpd_req_t *r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "Content-Security-Policy",
                     "default-src 'self'; script-src 'self' 'unsafe-inline'; "
                     "style-src 'self' 'unsafe-inline'; img-src 'self' data:; "
                     "connect-src 'self'; frame-ancestors 'none'");
  return httpd_resp_send(r, (const char *)web_start, web_end - web_start - 1);
}
static esp_err_t status_get(httpd_req_t *r) {
  ic_status_t s;
  ic_app_status(&s);
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  cJSON *j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "self", s.self);
  cJSON_AddNumberToObject(j, "online", s.online);
  cJSON_AddBoolToObject(j, "tx", s.transmitting);
  cJSON_AddBoolToObject(j, "rx", s.receiving);
  cJSON_AddBoolToObject(j, "wifi", s.wifi_connected);
  cJSON_AddBoolToObject(j, "audio", s.audio_ok);
  cJSON_AddBoolToObject(j, "radio", s.radio_ok);
  cJSON_AddNumberToObject(j, "roomResult", s.room_result);
  cJSON_AddNumberToObject(j, "roomMembers", s.room_members);
  cJSON_AddStringToObject(j, "ip", s.ip);
  cJSON_AddNumberToObject(j, "freeHeap", s.free_heap);
  cJSON_AddNumberToObject(j, "largestHeap", s.largest_heap);
  cJSON_AddNumberToObject(j, "drops", s.drops);
  cJSON_AddNumberToObject(j, "rxPackets", s.rx_packets);
  cJSON_AddNumberToObject(j, "rxLost", s.rx_lost);
  cJSON_AddNumberToObject(j, "underrunSamples", s.underrun_samples);
  cJSON_AddNumberToObject(j, "battery", s.battery);
  cJSON_AddNumberToObject(j, "rssi", s.rssi);
  cJSON_AddBoolToObject(j, "keyLocked", s.key_locked);
  cJSON_AddBoolToObject(j, "updating", s.updating);
  cJSON_AddNumberToObject(j, "micGain", s.mic_gain);
  cJSON_AddNumberToObject(j, "noiseMode", s.noise_mode);
  cJSON_AddNumberToObject(j, "audioTestState", s.audio_test_state);
  cJSON_AddNumberToObject(j, "wifiReconnects", s.wifi_reconnects);
  cJSON_AddNumberToObject(j, "lastReconnectMs", s.last_reconnect_ms);
  cJSON_AddNumberToObject(j, "channel", s.channel);
  cJSON_AddNumberToObject(j, "mode", s.mode);
  cJSON_AddBoolToObject(j, "ap_enabled", s.ap_enabled);
  cJSON_AddStringToObject(j, "ap_ssid", s.ap_ssid);
  cJSON_AddStringToObject(j, "sta_ssid", s.sta_ssid);
  cJSON_AddStringToObject(j, "room", s.room);
  cJSON_AddNumberToObject(j, "buttonTestMask", s.button_test_mask);
  cJSON_AddBoolToObject(j, "buttonTestActive", s.button_test_active);
  cJSON_AddStringToObject(j, "version", esp_app_get_description()->version);
  uint32_t ticket;
  unsigned result;
  ic_app_save_result(&ticket, &result);
  cJSON_AddNumberToObject(j, "configTicket", ticket);
  cJSON_AddNumberToObject(j, "configResult", result);
  return json_response(r, j);
}
static esp_err_t config_get(httpd_req_t *r) {
  ic_config_t c;
  uint32_t revision;
  if (!authorize(r, &c, &revision))
    return ESP_OK;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "revision", revision);
  cJSON_AddNumberToObject(j, "mode", c.mode);
  cJSON_AddNumberToObject(j, "channel", c.channel);
  cJSON_AddNumberToObject(j, "group", c.group);
  cJSON_AddNumberToObject(j, "volume", c.volume);
  cJSON_AddNumberToObject(j, "screen_seconds", c.screen_seconds);
  cJSON_AddStringToObject(j, "ap_ssid", c.ap_ssid);
  cJSON_AddStringToObject(j, "room", c.room);
  cJSON_AddStringToObject(j, "nickname", c.nickname);
  cJSON_AddBoolToObject(j, "encrypted", !!c.pin[0]);
  cJSON *w = cJSON_AddArrayToObject(j, "wifi");
  for (unsigned i = 0; i < c.wifi_count; i++) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "ssid", c.wifi[i].ssid);
    cJSON_AddItemToArray(w, item);
  }
  cJSON *h = cJSON_AddArrayToObject(j, "history");
  for (unsigned i = 0; i < 6; i++)
    if (c.history[i][0])
      cJSON_AddItemToArray(h, cJSON_CreateString(c.history[i]));
  return json_response(r, j);
}
static bool number(cJSON *j, const char *key, unsigned *v, unsigned maximum) {
  cJSON *item = cJSON_GetObjectItemCaseSensitive(j, key);
  if (!item)
    return true;
  if (!cJSON_IsNumber(item) || item->valuedouble < 0 ||
      item->valuedouble > maximum || item->valuedouble != item->valueint)
    return false;
  *v = (unsigned)item->valueint;
  return true;
}
static bool string(cJSON *j, const char *key, char *out, size_t capacity,
                   bool retain_blank) {
  cJSON *item = cJSON_GetObjectItemCaseSensitive(j, key);
  if (!item)
    return true;
  if (!cJSON_IsString(item) || strlen(item->valuestring) >= capacity)
    return false;
  if (retain_blank && !item->valuestring[0])
    return true;
  memset(out, 0, capacity);
  memcpy(out, item->valuestring, strlen(item->valuestring));
  return true;
}
static esp_err_t config_post(httpd_req_t *r) {
  ic_config_t c, old;
  uint32_t revision;
  if (!authorize(r, &c, &revision))
    return ESP_OK;
  old = c;
  cJSON *j = body(r);
  if (!j)
    return ESP_OK;
  if (cJSON_GetObjectItemCaseSensitive(j, "relay_host") ||
      cJSON_GetObjectItemCaseSensitive(j, "relay_port")) {
    cJSON_Delete(j);
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                               "Relay endpoint is fixed; enter room only");
  }
  if (cJSON_GetObjectItemCaseSensitive(j, "ap_enabled") ||
      cJSON_GetObjectItemCaseSensitive(j, "ap_password")) {
    cJSON_Delete(j);
    return httpd_resp_send_err(
        r, HTTPD_400_BAD_REQUEST,
        "Hotspot is open and managed automatically");
  }
  cJSON *version = cJSON_GetObjectItemCaseSensitive(j, "revision");
  if (!cJSON_IsNumber(version) || version->valuedouble != revision) {
    cJSON_Delete(j);
    httpd_resp_set_status(r, "409 Conflict");
    return httpd_resp_send(r, "Settings changed; reload before saving",
                           HTTPD_RESP_USE_STRLEN);
  }
  bool ok = true;
  unsigned v;
#define FIELD(name, max)                                                       \
  do {                                                                         \
    v = c.name;                                                                \
    ok = ok && number(j, #name, &v, max);                                      \
    c.name = v;                                                                \
  } while (0)
  FIELD(mode, 2);
  FIELD(channel, 13);
  FIELD(group, 7);
  FIELD(volume, 100);
  FIELD(screen_seconds, 300);
#undef FIELD
  ok = ok && string(j, "ap_ssid", c.ap_ssid, 33, false) &&
       string(j, "pin", c.pin, 11, true) &&
       string(j, "room", c.room, 12, false) &&
       string(j, "nickname", c.nickname, 33, false);
  if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "clear_pin")))
    c.pin[0] = 0;
  cJSON *wifi = cJSON_GetObjectItemCaseSensitive(j, "wifi");
  if (wifi) {
    int n = cJSON_GetArraySize(wifi);
    if (!cJSON_IsArray(wifi) || n > 8)
      ok = false;
    else {
      memset(c.wifi, 0, sizeof(c.wifi));
      c.wifi_count = (uint8_t)n;
      for (int i = 0; i < n; i++) {
        cJSON *w = cJSON_GetArrayItem(wifi, i);
        ok = ok && string(w, "ssid", c.wifi[i].ssid, 33, false) &&
             string(w, "password", c.wifi[i].password, 65, false);
        if (!c.wifi[i].password[0] &&
            !cJSON_IsTrue(
                cJSON_GetObjectItemCaseSensitive(w, "clear_password")))
          for (unsigned k = 0; k < old.wifi_count; k++)
            if (!strcmp(c.wifi[i].ssid, old.wifi[k].ssid))
              memcpy(c.wifi[i].password, old.wifi[k].password, 65);
        for (int k = 0; k < i; k++)
          if (!strcmp(c.wifi[k].ssid, c.wifi[i].ssid))
            ok = false;
      }
    }
  }
  cJSON *bmp = cJSON_GetObjectItemCaseSensitive(j, "nick_bitmap");
  if (bmp) {
    if (!cJSON_IsArray(bmp) || cJSON_GetArraySize(bmp) != 192)
      ok = false;
    else
      for (int i = 0; i < 192; i++) {
        cJSON *b = cJSON_GetArrayItem(bmp, i);
        if (!cJSON_IsNumber(b) || b->valuedouble < 0 || b->valuedouble > 255 ||
            b->valuedouble != b->valueint)
          ok = false;
        else
          c.nick_bitmap[i] = (uint8_t)b->valueint;
      }
  }
  if (c.room[0])
    ic_room_history_add(c.history, c.room);
  cJSON_Delete(j);
  if (!ok || !ic_config_valid(&c))
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                               "Invalid field or length");
  uint32_t ticket;
  if (!ic_app_set_config(&c, revision, &ticket))
    return busy_response(r, "Busy; retry when idle");
  cJSON *reply = cJSON_CreateObject();
  cJSON_AddBoolToObject(reply, "queued", true);
  cJSON_AddBoolToObject(reply, "restart", ic_config_requires_restart(&old, &c));
  cJSON_AddNumberToObject(reply, "ticket", ticket);
  return json_response(r, reply);
}
static esp_err_t scan_api(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  if (r->method == HTTP_POST) {
    cJSON *j = body(r);
    if (!j)
      return ESP_OK;
    cJSON_Delete(j);
    ic_status_t s;
    ic_app_status(&s);
    if (s.transmitting || s.receiving || s.updating)
      return busy_response(r, "Retry scan when idle");
    if (!ic_net_scan_begin())
      return busy_response(r, "Scan already running");
    return httpd_resp_send(r, "{\"queued\":true}", HTTPD_RESP_USE_STRLEN);
  }
  ic_scan_result_t result;
  ic_net_scan_result(&result);
  cJSON *j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "state", result.state);
  cJSON *items = cJSON_AddArrayToObject(j, "networks");
  for (unsigned i = 0; i < result.count; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "ssid", result.entries[i].ssid);
    cJSON_AddNumberToObject(e, "rssi", result.entries[i].rssi);
    cJSON_AddBoolToObject(e, "open", result.entries[i].open);
    cJSON_AddItemToArray(items, e);
  }
  return json_response(r, j);
}
static esp_err_t button_test_post(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  cJSON *j = body(r);
  if (!j)
    return ESP_OK;
  cJSON_Delete(j);
  if (!ic_app_button_test_begin())
    return busy_response(r, "Button test unavailable or busy");
  return httpd_resp_send(r, "{\"queued\":true}", HTTPD_RESP_USE_STRLEN);
}
static esp_err_t audio_test_post(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  cJSON *j = body(r);
  if (!j)
    return ESP_OK;
  cJSON_Delete(j);
  if (!ic_app_audio_test_begin())
    return busy_response(r, "Audio test unavailable or busy");
  return httpd_resp_send(r, "{\"queued\":true}", HTTPD_RESP_USE_STRLEN);
}
static esp_err_t room_post(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  cJSON *j = body(r);
  if (!j)
    return ESP_OK;
  ic_command_t command = {.type = IC_CMD_ROOM, .value = 1};
  bool ok = string(j, "room", command.room, 12, false) &&
            number(j, "op", &command.value, 3) && command.value >= 1 &&
            ic_valid_room(command.room);
  cJSON_Delete(j);
  if (!ok)
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                               "Enter a 6-11 character room");
  if (!ic_app_command(&command))
    return busy_response(r, "Busy");
  return httpd_resp_send(r, "{\"queued\":true}", HTTPD_RESP_USE_STRLEN);
}
static esp_err_t reset_post(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  cJSON *j = body(r);
  if (!j)
    return ESP_OK;
  bool yes = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "confirm"));
  cJSON_Delete(j);
  ic_command_t command = {.type = IC_CMD_RESET};
  if (!yes)
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                               "Confirmation required");
  if (!ic_app_command(&command))
    return busy_response(r, "Busy");
  return httpd_resp_send(r, "{\"queued\":true}", HTTPD_RESP_USE_STRLEN);
}
static esp_err_t update_post(httpd_req_t *r) {
  ic_config_t c;
  if (!authorize(r, &c, NULL))
    return ESP_OK;
  const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
  if (!target || r->content_len < 256 || r->content_len > target->size)
    return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST,
                               "Upload ESP32-C3 application bin, not full.bin");
  if (!ic_app_update_begin())
    return busy_response(r, "Audio did not become idle");
  esp_ota_handle_t handle = 0;
  bool opened = false, success = false;
  esp_err_t e = esp_ota_begin(target, r->content_len, &handle);
  if (e == ESP_OK) {
    opened = true;
    uint8_t chunk[1024];
    size_t got = 0;
    while (got < r->content_len) {
      size_t remaining = r->content_len - got,
             take = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
      int n = httpd_req_recv(r, (char *)chunk, take);
      if (n <= 0) {
        e = ESP_FAIL;
        break;
      }
      e = esp_ota_write(handle, chunk, (size_t)n);
      if (e != ESP_OK)
        break;
      got += (size_t)n;
    }
    if (e == ESP_OK) {
      e = esp_ota_end(handle);
      opened = false;
    }
    if (e == ESP_OK) {
      e = esp_ota_set_boot_partition(target);
      success = e == ESP_OK;
    }
  }
  if (opened)
    esp_ota_abort(handle);
  ic_app_update_end(success);
  if (!success)
    return httpd_resp_send_err(
        r, HTTPD_400_BAD_REQUEST,
        "Image validation/upload failed; current firmware retained");
  return httpd_resp_send(r, "{\"restart\":true}", HTTPD_RESP_USE_STRLEN);
}
static esp_err_t not_found(httpd_req_t *r, httpd_err_code_t error) {
  (void)error;
  httpd_resp_set_status(r, "302 Found");
  httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
  return httpd_resp_send(r, "", 0);
}
void ic_web_start(void) {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.stack_size = 8192;
  config.max_uri_handlers = 16;
  config.max_open_sockets = 3;
  config.lru_purge_enable = true;
  config.recv_wait_timeout = 3;
  config.send_wait_timeout = 3;
  httpd_handle_t server = NULL;
  esp_err_t e = httpd_start(&server, &config);
  if (e != ESP_OK) {
    ESP_LOGE(TAG, "HTTP unavailable: %s", esp_err_to_name(e));
    return;
  }
  const httpd_uri_t uris[] = {
      {.uri = "/", .method = HTTP_GET, .handler = root},
      {.uri = "/api/status", .method = HTTP_GET, .handler = status_get},
      {.uri = "/scan", .method = HTTP_GET, .handler = root},
      {.uri = "/update", .method = HTTP_GET, .handler = root},
      {.uri = "/api/config", .method = HTTP_GET, .handler = config_get},
      {.uri = "/api/config", .method = HTTP_POST, .handler = config_post},
      {.uri = "/api/room", .method = HTTP_POST, .handler = room_post},
      {.uri = "/api/reset", .method = HTTP_POST, .handler = reset_post},
      {.uri = "/api/update", .method = HTTP_POST, .handler = update_post},
      {.uri = "/api/scan", .method = HTTP_GET, .handler = scan_api},
      {.uri = "/api/scan", .method = HTTP_POST, .handler = scan_api},
      {.uri = "/api/buttons", .method = HTTP_POST, .handler = button_test_post},
      {.uri = "/api/audio-test",
       .method = HTTP_POST,
       .handler = audio_test_post},
  };
  for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uris[i]));
  httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
