#include "intercom_net.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "intercom_runtime.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mbedtls/aes.h"
#include "mbedtls/sha256.h"
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ic_net";
static ic_config_t cfg;
static QueueHandle_t rx_queue;
static esp_netif_t *sta_if, *ap_if;
static atomic_bool connected, ap_active;
static atomic_uint drops;
static atomic_int now_rssi;
static int udp_fd = -1, dns_fd = -1;
static const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
static portMUX_TYPE destination_lock = portMUX_INITIALIZER_UNLOCKED;
static struct sockaddr_in destination;
static bool destination_ready;
static char ap_name[33];
static mbedtls_aes_context aes_enc, aes_dec;
static uint32_t self_id;
static atomic_uint scan_state, network_tick;
static atomic_bool scan_done, scan_failed, disconnected_event, got_ip_event;
static ic_wifi_policy_t wifi_policy;
static int connecting_index = -1;
static bool connecting;
static uint32_t connect_started;
static atomic_uint disconnected_since_ms;
static atomic_bool ever_connected;
enum { SCAN_IDLE, SCAN_MANUAL, SCAN_CONNECT };
static unsigned active_scan;
static portMUX_TYPE scan_lock = portMUX_INITIALIZER_UNLOCKED;
static ic_scan_result_t scan_result;
void ic_net_ssid(char out[33]) {
  out[0] = 0;
  if (!ic_net_connected())
    return;
  wifi_config_t station;
  if (esp_wifi_get_config(WIFI_IF_STA, &station) == ESP_OK) {
    memcpy(out, station.sta.ssid, 32);
    out[32] = 0;
  }
}
bool ic_net_scan_begin(void) {
  unsigned state = atomic_load(&scan_state);
  if (state == 1 || state == 2)
    return false;
  return atomic_compare_exchange_strong(&scan_state, &state, 1);
}
void ic_net_scan_result(ic_scan_result_t *r) {
  portENTER_CRITICAL(&scan_lock);
  *r = scan_result;
  portEXIT_CRITICAL(&scan_lock);
  r->state = atomic_load(&scan_state);
}
static void connect_records(const wifi_ap_record_t *records, unsigned count,
                            uint32_t now) {
  if (!cfg.wifi_count || connecting || ic_net_connected())
    return;
  int rssi[IC_WIFI_SLOTS];
  for (unsigned i = 0; i < IC_WIFI_SLOTS; i++)
    rssi[i] = -128;
  for (unsigned i = 0; i < count; i++)
    for (unsigned k = 0; k < cfg.wifi_count; k++)
      if (!strcmp((const char *)records[i].ssid, cfg.wifi[k].ssid) &&
          records[i].rssi > rssi[k])
        rssi[k] = records[i].rssi;
  int selected = ic_wifi_choose(&wifi_policy, rssi, cfg.wifi_count, now);
  if (selected < 0)
    return;
  wifi_config_t station = {0};
  memcpy(station.sta.ssid, cfg.wifi[selected].ssid,
         strlen(cfg.wifi[selected].ssid));
  memcpy(station.sta.password, cfg.wifi[selected].password,
         strlen(cfg.wifi[selected].password));
  station.sta.pmf_cfg.capable = true;
  if (esp_wifi_set_config(WIFI_IF_STA, &station) != ESP_OK ||
      esp_wifi_connect() != ESP_OK) {
    ic_wifi_failed(&wifi_policy, (unsigned)selected, now);
    return;
  }
  connecting_index = selected;
  connecting = true;
  connect_started = now;
}
static uint32_t scan_started;
static void start_scan(unsigned mode) {
  scan_started = (uint32_t)(esp_timer_get_time() / 1000);
  active_scan = mode;
  atomic_store(&scan_done, false);
  atomic_store(&scan_failed, false);
  wifi_scan_config_t request = {.show_hidden = false,
                                .scan_time.active = {.min = 0, .max = 120}};
  /* Nonblocking SDK scan: this task keeps draining UDP and captive DNS. */
  if (esp_wifi_scan_start(&request, false) != ESP_OK) {
    active_scan = SCAN_IDLE;
    if (mode == SCAN_MANUAL)
      atomic_store(&scan_state, 4);
  } else if (mode == SCAN_MANUAL)
    atomic_store(&scan_state, 2);
}
static void finish_scan(uint32_t now) {
  if (!atomic_exchange(&scan_done, false) || active_scan == SCAN_IDLE)
    return;
  unsigned mode = active_scan;
  active_scan = SCAN_IDLE;
  wifi_ap_record_t *records = calloc(IC_SCAN_MAX, sizeof(*records));
  uint16_t count = IC_SCAN_MAX;
  bool ok = records && !atomic_load(&scan_failed) &&
            esp_wifi_scan_get_ap_records(&count, records) == ESP_OK;
  if (mode == SCAN_MANUAL) {
    ic_scan_result_t *result = calloc(1, sizeof(*result));
    if (!result)
      ok = false;
    if (ok)
      for (unsigned i = 0; i < count; i++) {
        if (!records[i].ssid[0])
          continue;
        unsigned k = 0;
        for (; k < result->count; k++)
          if (!strcmp(result->entries[k].ssid, (const char *)records[i].ssid))
            break;
        if (k < result->count)
          continue;
        ic_scan_entry_t *e = &result->entries[result->count++];
        memcpy(e->ssid, records[i].ssid, 32);
        e->ssid[32] = 0;
        e->rssi = records[i].rssi;
        e->open = records[i].authmode == WIFI_AUTH_OPEN;
      }
    if (result) {
      portENTER_CRITICAL(&scan_lock);
      scan_result = *result;
      portEXIT_CRITICAL(&scan_lock);
      free(result);
    }
    atomic_store(&scan_state, ok ? 3 : 4);
  }
  if (ok)
    connect_records(records, count, now);
  else
    esp_wifi_clear_ap_list();
  free(records);
}

static void event(void *arg, esp_event_base_t base, int32_t id, void *data) {
  (void)arg;
  (void)data;
  if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    atomic_store(&connected, true);
    atomic_store(&got_ip_event, true);
    atomic_store(&ever_connected, true);
    atomic_store(&disconnected_since_ms, 0);
  }
  if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    const wifi_event_sta_scan_done_t *done = data;
    atomic_store(&scan_failed, done && done->status != 0);
    atomic_store(&scan_done, true);
  }
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    atomic_store(&connected, false);
    atomic_store(&disconnected_event, true);
    if (atomic_load(&ever_connected))
      atomic_store(&disconnected_since_ms,
                   (uint32_t)(esp_timer_get_time() / 1000));
    portENTER_CRITICAL(&destination_lock);
    destination_ready = false;
    portEXIT_CRITICAL(&destination_lock);
  }
}
static void on_now(const esp_now_recv_info_t *info, const uint8_t *wire,
                   int n) {
  if (info && info->rx_ctrl)
    atomic_store(&now_rssi, info->rx_ctrl->rssi);
  (void)info;
  if (cfg.mode != IC_DIRECT || n <= 0)
    return;
  ic_packet_t p;
  if (!ic_decode(&p, false, wire, (size_t)n) ||
      xQueueSend(rx_queue, &p, 0) != pdTRUE)
    atomic_fetch_add(&drops, 1);
}
static void aes_payload(ic_packet_t *p, bool encrypt) {
  size_t n = p->payload_bytes & ~(size_t)15;
  for (size_t o = 0; o < n; o += 16)
    mbedtls_aes_crypt_ecb(encrypt ? &aes_enc : &aes_dec,
                          encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT,
                          p->payload + o, p->payload + o);
}
bool ic_net_decrypt(ic_packet_t *p) {
  if (!!(p->flags & IC_ENCRYPTED) != !!cfg.pin[0])
    return false;
  if (cfg.pin[0])
    aes_payload(p, false);
  return true;
}
bool ic_net_connected(void) { return atomic_load(&connected); }
bool ic_net_ap_active(void) { return atomic_load(&ap_active); }
int ic_net_rssi(void) { return atomic_load(&now_rssi); }
unsigned ic_net_drops(void) { return atomic_load(&drops); }
unsigned ic_net_channel(void) {
  uint8_t ch = cfg.channel;
  wifi_second_chan_t second;
  (void)esp_wifi_get_channel(&ch, &second);
  return ch;
}
void ic_net_ip(char out[16]) {
  esp_netif_ip_info_t info = {0};
  if (sta_if && esp_netif_get_ip_info(sta_if, &info) == ESP_OK &&
      ic_net_connected())
    snprintf(out, 16, IPSTR, IP2STR(&info.ip));
  else if (ic_net_ap_active())
    strcpy(out, "192.168.4.1");
  else
    strcpy(out, "-");
}
void ic_net_ap_name(char out[33]) { memcpy(out, ap_name, 33); }
static void set_destination(void) {
  struct sockaddr_in d = {.sin_family = AF_INET,
                          .sin_port = htons(IC_UDP_PORT)};
  bool ready = false;
  if (ic_net_connected()) {
    if (cfg.mode == IC_LAN) {
      esp_netif_ip_info_t info;
      if (esp_netif_get_ip_info(sta_if, &info) == ESP_OK) {
        d.sin_addr.s_addr = info.ip.addr | ~info.netmask.addr;
        ready = true;
      }
    } else if (cfg.mode == IC_WAN) {
      struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM},
                      *answer = NULL;
      if (getaddrinfo(IC_RELAY_HOST, NULL, &hints, &answer) == 0 && answer) {
        d.sin_addr = ((struct sockaddr_in *)answer->ai_addr)->sin_addr;
        ready = true;
        freeaddrinfo(answer);
      }
    }
  }
  portENTER_CRITICAL(&destination_lock);
  destination = d;
  destination_ready = ready;
  portEXIT_CRITICAL(&destination_lock);
}
bool ic_net_send(ic_packet_t *p, bool encrypt) {
  uint8_t wire[IC_MAX_PACKET];
  bool udp = cfg.mode != IC_DIRECT;
  p->sender = self_id;
  if (encrypt && cfg.pin[0]) {
    p->flags |= IC_ENCRYPTED;
    if (!udp) {
      size_t rounded = (p->payload_bytes + 15) & ~(size_t)15;
      memset(p->payload + p->payload_bytes, 0, rounded - p->payload_bytes);
      p->payload_bytes = rounded;
    }
    aes_payload(p, true);
  }
  size_t n = ic_encode(wire, sizeof(wire), udp, p);
  if (!n)
    return false;
  if (!udp)
    return esp_now_send(broadcast, wire, n) == ESP_OK;
  struct sockaddr_in d;
  bool ready;
  portENTER_CRITICAL(&destination_lock);
  d = destination;
  ready = destination_ready;
  portEXIT_CRITICAL(&destination_lock);
  return ready && udp_fd >= 0 &&
         sendto(udp_fd, wire, n, MSG_DONTWAIT, (struct sockaddr *)&d,
                sizeof(d)) == (int)n;
}
bool ic_net_room(uint8_t op, const char *room) {
  if (cfg.mode != IC_WAN || !ic_valid_room(room) || op < 1 || op > 3)
    return false;
  ic_packet_t p = {.type = IC_ROOM, .group = 0};
  size_t n = strlen(room);
  p.payload[0] = 'R';
  p.payload[1] = 'M';
  p.payload[2] = op;
  p.payload[3] = (uint8_t)n;
  memcpy(p.payload + 4, room, n);
  p.payload_bytes = 4 + n;
  return ic_net_send(&p, false);
}
void ic_net_receive(void) {
  if (cfg.mode == IC_DIRECT || udp_fd < 0)
    return;
  uint8_t wire[IC_MAX_PACKET + 1];
  struct sockaddr_in from;
  socklen_t length = sizeof(from);
  for (int i = 0; i < 8; i++) {
    int n = recvfrom(udp_fd, wire, sizeof(wire), MSG_DONTWAIT,
                     (struct sockaddr *)&from, &length);
    if (n < 0)
      break;
    if (cfg.mode == IC_WAN) {
      struct sockaddr_in d;
      bool ready;
      portENTER_CRITICAL(&destination_lock);
      d = destination;
      ready = destination_ready;
      portEXIT_CRITICAL(&destination_lock);
      if (!ready || from.sin_addr.s_addr != d.sin_addr.s_addr ||
          from.sin_port != d.sin_port)
        continue;
    }
    ic_packet_t p;
    if (!ic_decode(&p, true, wire, (size_t)n) ||
        xQueueSend(rx_queue, &p, 0) != pdTRUE)
      atomic_fetch_add(&drops, 1);
  }
}
static void dns_poll(void) {
  if (dns_fd < 0 || !ic_net_ap_active())
    return;
  uint8_t b[272];
  struct sockaddr_in from;
  socklen_t len = sizeof(from);
  int n =
      recvfrom(dns_fd, b, 256, MSG_DONTWAIT, (struct sockaddr *)&from, &len);
  if (n < 17 || (b[2] & 0x80) || b[4] != 0 || b[5] != 1)
    return;
  size_t end = 12;
  while (end < (size_t)n && b[end]) {
    unsigned label = b[end];
    if (label > 63 || end + label + 1 >= (size_t)n)
      return;
    end += label + 1;
  }
  if (end + 5 > (size_t)n)
    return;
  end++;
  if (b[end] != 0 || b[end + 1] != 1 || b[end + 2] != 0 || b[end + 3] != 1)
    return;
  end += 4;
  b[2] = 0x81;
  b[3] = 0x80;
  b[6] = 0;
  b[7] = 1;
  b[8] = b[9] = b[10] = b[11] = 0;
  const uint8_t answer[] = {0xc0, 0x0c, 0, 1, 0,   1,   0, 0,
                            0,    30,   0, 4, 192, 168, 4, 1};
  memcpy(b + end, answer, sizeof(answer));
  (void)sendto(dns_fd, b, end + sizeof(answer), 0, (struct sockaddr *)&from,
               len);
}
uint32_t ic_net_health_tick(void) { return atomic_load(&network_tick); }
void ic_net_tick(uint32_t now) {
  (void)now;
  dns_poll();
}
static esp_err_t set_ap_active(bool enabled) {
  if (ic_net_ap_active() == enabled)
    return ESP_OK;
  esp_err_t e;
  if (enabled) {
    e = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (e == ESP_OK) {
      wifi_config_t ap = {0};
      memcpy(ap.ap.ssid, ap_name, strlen(ap_name));
      ap.ap.ssid_len = (uint8_t)strlen(ap_name);
      ap.ap.channel = cfg.channel;
      ap.ap.max_connection = 1;
      ap.ap.authmode = WIFI_AUTH_OPEN;
      e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    }
  } else {
    e = esp_wifi_set_mode(WIFI_MODE_STA);
  }
  if (e == ESP_OK)
    atomic_store(&ap_active, enabled);
  else
    ESP_LOGW(TAG, "Could not %s configuration hotspot (%s)",
             enabled ? "start" : "stop", esp_err_to_name(e));
  return e;
}
static void maintenance(void *arg) {
  (void)arg;
  uint32_t last_scan = 0, last_resolve = 0;
  bool watched = esp_task_wdt_add(NULL) == ESP_OK;
  for (;;) {
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (atomic_exchange(&disconnected_event, false)) {
      if (connecting_index >= 0)
        ic_wifi_failed(&wifi_policy, (unsigned)connecting_index, now);
      connecting = false;
      connecting_index = -1;
      last_scan = 0;
    }
    if (atomic_exchange(&got_ip_event, false)) {
      if (connecting_index >= 0)
        ic_wifi_succeeded(&wifi_policy, (unsigned)connecting_index);
      connecting = false;
      last_resolve = 0;
      (void)set_ap_active(false);
    }
    if (connecting && (uint32_t)(now - connect_started) >= 10000) {
      (void)esp_wifi_disconnect();
      ic_wifi_failed(&wifi_policy, (unsigned)connecting_index, now);
      connecting = false;
      connecting_index = -1;
      last_scan = 0;
    }
    if (active_scan != SCAN_IDLE && (uint32_t)(now - scan_started) >= 5000) {
      (void)esp_wifi_scan_stop();
      atomic_store(&scan_failed, true);
      atomic_store(&scan_done, true);
    }
    finish_scan(now);
    if (active_scan == SCAN_IDLE && !connecting) {
      if (atomic_load(&scan_state) == 1)
        start_scan(SCAN_MANUAL);
      else if (cfg.wifi_count && !ic_net_connected() &&
               (!last_scan || (uint32_t)(now - last_scan) >= 2000)) {
        last_scan = now;
        start_scan(SCAN_CONNECT);
      }
    }
    bool open_ap = ic_wifi_ap_should_enable(
        ic_net_connected(), cfg.wifi_count != 0, ic_net_ap_active(), now,
        atomic_load(&disconnected_since_ms));
    if (open_ap != ic_net_ap_active())
      (void)set_ap_active(open_ap);
    if (ic_net_connected() &&
        (!last_resolve || (uint32_t)(now - last_resolve) >= 15000)) {
      last_resolve = now;
      set_destination();
    }
    ic_net_tick(now);
    ic_net_receive();
    atomic_store(&network_tick, now);
    if (watched)
      (void)esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
esp_err_t ic_net_init(const ic_config_t *c, QueueHandle_t q, uint32_t self) {
  cfg = *c;
  rx_queue = q;
  self_id = self;
  mbedtls_aes_init(&aes_enc);
  mbedtls_aes_init(&aes_dec);
  if (cfg.pin[0]) {
    uint8_t digest[32];
    mbedtls_sha256((const uint8_t *)cfg.pin, strlen(cfg.pin), digest, 0);
    mbedtls_aes_setkey_enc(&aes_enc, digest, 128);
    mbedtls_aes_setkey_dec(&aes_dec, digest, 128);
    memset(digest, 0, sizeof(digest));
  }
  esp_err_t e = esp_netif_init();
  if (e != ESP_OK)
    return e;
  e = esp_event_loop_create_default();
  if (e != ESP_OK)
    return e;
  sta_if = esp_netif_create_default_wifi_sta();
  if (!sta_if)
    return ESP_ERR_NO_MEM;
  ap_if = esp_netif_create_default_wifi_ap();
  if (!ap_if)
    return ESP_ERR_NO_MEM;
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  e = esp_wifi_init(&init);
  if (e != ESP_OK)
    return e;
  e = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (e != ESP_OK)
    return e;
  e = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, NULL);
  if (e != ESP_OK)
    return e;
  e = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event, NULL);
  if (e != ESP_OK)
    return e;
  bool start_ap = cfg.wifi_count == 0;
  e = esp_wifi_set_mode(start_ap ? WIFI_MODE_APSTA : WIFI_MODE_STA);
  if (e != ESP_OK)
    return e;
  snprintf(ap_name, sizeof(ap_name), "DJ-%05lX", (unsigned long)self);
  if (cfg.ap_ssid[0])
    memcpy(ap_name, cfg.ap_ssid, sizeof(ap_name));
  if (start_ap) {
    wifi_config_t ap = {0};
    memcpy(ap.ap.ssid, ap_name, strlen(ap_name));
    ap.ap.ssid_len = (uint8_t)strlen(ap_name);
    ap.ap.channel = cfg.channel;
    ap.ap.max_connection = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (e != ESP_OK)
      return e;
  }
  e = esp_wifi_start();
  if (e != ESP_OK)
    return e;
  atomic_store(&ap_active, start_ap);
  atomic_store(&disconnected_since_ms,
               (uint32_t)(esp_timer_get_time() / 1000));
  (void)esp_wifi_set_ps(
      WIFI_PS_NONE); /* low-latency streaming; idle backlight still sleeps */
  e = esp_wifi_set_channel(cfg.channel, WIFI_SECOND_CHAN_NONE);
  if (e != ESP_OK)
    return e;
  if (cfg.mode == IC_DIRECT) {
    e = esp_now_init();
    if (e != ESP_OK)
      return e;
    e = esp_now_register_recv_cb(on_now);
    if (e != ESP_OK)
      return e;
    esp_now_peer_info_t peer = {
        .channel = 0, .ifidx = WIFI_IF_STA, .encrypt = false};
    memcpy(peer.peer_addr, broadcast, 6);
    e = esp_now_add_peer(&peer);
    if (e != ESP_OK)
      return e;
  } else {
    udp_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp_fd < 0)
      return ESP_FAIL;
    int one = 1;
    setsockopt(udp_fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    struct sockaddr_in bind_addr = {.sin_family = AF_INET,
                                    .sin_port = htons(IC_UDP_PORT),
                                    .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(udp_fd, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) < 0) {
      close(udp_fd);
      udp_fd = -1;
      return ESP_FAIL;
    }
    fcntl(udp_fd, F_SETFL, O_NONBLOCK);
  }
  {
    dns_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in d = {.sin_family = AF_INET,
                            .sin_port = htons(53),
                            .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (dns_fd >= 0 && bind(dns_fd, (struct sockaddr *)&d, sizeof(d)) == 0)
      fcntl(dns_fd, F_SETFL, O_NONBLOCK);
    else {
      if (dns_fd >= 0)
        close(dns_fd);
      dns_fd = -1;
      ESP_LOGW(TAG, "Captive DNS unavailable; use 192.168.4.1");
    }
  }
  if (xTaskCreate(maintenance, "ic_network", 6144, NULL, 3, NULL) != pdPASS)
    return ESP_ERR_NO_MEM;
  return ESP_OK;
}
