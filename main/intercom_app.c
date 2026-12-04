#include "intercom_app.h"
#include "bsp_audio.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "intercom_net.h"
#include "intercom_runtime.h"
#include "nvs_flash.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "intercom";
static ic_config_t cfg;
static ic_extras_t extras;
static ic_receiver_t receiver;
static ic_status_t status;
static SemaphoreHandle_t config_lock;
static portMUX_TYPE status_lock = portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t inputs, commands, configs, packets;
static atomic_bool ready, ptt_requested, input_inhibited, update_requested,
    update_idle, key_locked;
static atomic_uint restart_at;
static atomic_uint screen_timeout, button_test_at, button_test_mask;
static atomic_bool button_test_active;
/* 0 idle, 1 queued, 2 recording, 3 playing, 4 I/O complete, 5 failed. */
static atomic_uint audio_test_state;
static atomic_int battery_percent = -1;
/* Worker-owned room state; status is published as one locked snapshot. */
static unsigned room_result = 255, room_members;
static unsigned wifi_reconnects, last_reconnect_ms;
static uint32_t self_id;
static atomic_bool audio_ok;
static bool radio_ok, button_ok;
static uint16_t sequence;
static atomic_uint audio_tick;
static atomic_bool pending_verify;
static void boot_failure(void) {
  if (pending_verify) {
    ESP_LOGE(TAG, "Startup health check failed; rolling back OTA");
    esp_err_t error = esp_ota_mark_app_invalid_rollback_and_reboot();
    ESP_LOGE(TAG, "Rollback unavailable: %s", esp_err_to_name(error));
  }
}

static uint32_t config_revision = 1;
static atomic_bool config_pending;
static uint32_t save_ticket;
static unsigned save_result;
typedef struct {
  ic_config_t value;
  uint32_t revision, ticket;
} config_request_t;
typedef struct {
  unsigned btn, ev;
} input_t;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
unsigned ic_app_random_room(void) { return 100000 + esp_random() % 900000; }
void ic_app_status(ic_status_t *s) {
  portENTER_CRITICAL(&status_lock);
  *s = status;
  portEXIT_CRITICAL(&status_lock);
}
bool ic_app_config_snapshot(ic_config_t *c, uint32_t *revision) {
  if (!config_lock || xSemaphoreTake(config_lock, pdMS_TO_TICKS(100)) != pdTRUE)
    return false;
  *c = cfg;
  if (revision)
    *revision = config_revision;
  xSemaphoreGive(config_lock);
  return true;
}
bool ic_app_config(ic_config_t *c) { return ic_app_config_snapshot(c, NULL); }
void ic_app_save_result(uint32_t *ticket, unsigned *result) {
  portENTER_CRITICAL(&status_lock);
  *ticket = save_ticket;
  *result = save_result;
  portEXIT_CRITICAL(&status_lock);
}
static void save_completed(uint32_t ticket, unsigned result) {
  portENTER_CRITICAL(&status_lock);
  save_ticket = ticket;
  save_result = result;
  portEXIT_CRITICAL(&status_lock);
}
bool ic_app_command(const ic_command_t *c) {
  return atomic_load(&ready) && !atomic_load(&restart_at) &&
         !atomic_load(&update_requested) &&
         xQueueSend(commands, c, 0) == pdTRUE;
}
bool ic_app_set_config(const ic_config_t *c, uint32_t revision,
                       uint32_t *ticket) {
  if (!ic_config_valid(c) || !atomic_load(&ready) || atomic_load(&restart_at) ||
      atomic_load(&update_requested) || atomic_exchange(&config_pending, true))
    return false;
  static atomic_uint next_ticket;
  /* FreeRTOS copies the request by value; keep this 1.3 KiB snapshot off
   * the calling UI/HTTP stack and release it as soon as it is queued. */
  config_request_t *request = malloc(sizeof(*request));
  if (!request) {
    atomic_store(&config_pending, false);
    return false;
  }
  request->value = *c;
  request->revision = revision;
  request->ticket = atomic_fetch_add(&next_ticket, 1) + 1;
  uint32_t id = request->ticket;
  save_completed(id, IC_SAVE_PENDING);
  bool queued = xQueueSend(configs, request, 0) == pdTRUE;
  free(request);
  if (!queued) {
    save_completed(id, IC_SAVE_FAILED);
    atomic_store(&config_pending, false);
    return false;
  }
  if (ticket)
    *ticket = id;
  return true;
}
void ic_app_restart(void) {
  atomic_store(&restart_at, now_ms() + 1500);
  atomic_store(&input_inhibited, true);
  atomic_store(&ptt_requested, false);
}
bool ic_app_button_test_begin(void) {
  if (!atomic_load(&ready) || !button_ok || atomic_load(&restart_at) ||
      atomic_load(&update_requested) ||
      (atomic_load(&audio_test_state) >= 1 &&
       atomic_load(&audio_test_state) <= 3))
    return false;
  ic_status_t s;
  ic_app_status(&s);
  if (s.transmitting || s.receiving || atomic_load(&button_test_active))
    return false;
  atomic_store(&button_test_mask, 0);
  atomic_store(&button_test_at, now_ms());
  atomic_store(&button_test_active, true);
  atomic_store(&ptt_requested, false);
  return true;
}
bool ic_app_audio_test_begin(void) {
  if (!atomic_load(&ready) || !audio_ok || atomic_load(&restart_at) ||
      atomic_load(&update_requested) || atomic_load(&button_test_active) ||
      atomic_load(&ptt_requested))
    return false;
  ic_status_t s;
  ic_app_status(&s);
  if (s.transmitting || s.receiving)
    return false;
  unsigned old = atomic_load(&audio_test_state);
  if (old >= 1 && old <= 3)
    return false;
  return atomic_compare_exchange_strong(&audio_test_state, &old, 1);
}
bool ic_app_update_begin(void) {
  if (atomic_load(&pending_verify) || atomic_exchange(&update_requested, true))
    return false;
  atomic_store(&ptt_requested, false);
  uint32_t start = now_ms();
  while (!atomic_load(&update_idle) && (uint32_t)(now_ms() - start) < 1000)
    vTaskDelay(pdMS_TO_TICKS(10));
  if (!atomic_load(&update_idle)) {
    atomic_store(&update_requested, false);
    return false;
  }
  return true;
}
void ic_app_update_end(bool restart) {
  if (restart)
    ic_app_restart();
  atomic_store(&update_requested, false);
}
static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user) {
  (void)user;
  bool testing = atomic_load(&button_test_active);
  if (testing && ev == BSP_BTN_PRESS)
    atomic_fetch_or(&button_test_mask, 1u << (unsigned)btn);
  if (btn == BSP_BTN_OK && ev == BSP_BTN_RELEASE)
    atomic_store(&ptt_requested, false);
  if (!atomic_load(&ready))
    return;
  if (btn == BSP_BTN_OK && ev == BSP_BTN_LONG && !testing &&
      !atomic_load(&input_inhibited) && !atomic_load(&key_locked) &&
      !atomic_load(&update_requested) &&
      !(atomic_load(&audio_test_state) >= 1 &&
        atomic_load(&audio_test_state) <= 3))
    atomic_store(&ptt_requested, true);
  const input_t in = {btn, ev};
  (void)xQueueSend(inputs, &in, 0);
}
static bool send_packet(uint8_t type, uint8_t flags, const int16_t *pcm,
                        size_t n) {
  ic_packet_t p = {.type = type,
                   .flags = flags,
                   .group = cfg.group,
                   .sequence = sequence++,
                   .samples = (uint16_t)n,
                   .payload_bytes = n * 2};
  for (size_t i = 0; i < n; i++) {
    uint16_t v = (uint16_t)pcm[i];
    p.payload[i * 2] = (uint8_t)v;
    p.payload[i * 2 + 1] = (uint8_t)(v >> 8);
  }
  return ic_net_send(&p, true);
}
static void send_nickname(void) {
  bool any = false;
  for (size_t i = 0; i < 192; i++)
    if (cfg.nick_bitmap[i]) {
      any = true;
      break;
    }
  if (any) {
    ic_packet_t p = {.type = IC_NICK,
                     .sequence = sequence++,
                     .group = cfg.group,
                     .payload_bytes = 192};
    /* UDP nickname's n is bytes; ESP-NOW nickname's n is zero. */
    p.samples = cfg.mode == IC_DIRECT ? 0 : 192;
    memcpy(p.payload, cfg.nick_bitmap, 192);
    ic_net_send(&p, true);
  }
  if (cfg.mode == IC_WAN && cfg.nickname[0]) {
    ic_packet_t p = {.type = IC_NICK_TEXT, .sequence = sequence++, .group = 0};
    p.payload_bytes = strlen(cfg.nickname);
    memcpy(p.payload, cfg.nickname, p.payload_bytes);
    ic_net_send(&p, false);
  }
}
static void room_reply(const ic_packet_t *p, uint32_t now, uint32_t *reply_ms) {
  if (cfg.mode != IC_WAN || p->sender || p->flags || p->payload_bytes < 5 ||
      p->payload[0] != 'R' || p->payload[1] != 'M')
    return;
  unsigned n = p->payload[4];
  if (n > 11 || p->payload_bytes != 5 + n || p->payload[2] > 7)
    return;
  char room[12] = {0};
  memcpy(room, p->payload + 5, n);
  if (n && !ic_valid_room(room))
    return;
  if (n && strcmp(cfg.room, room))
    return;
  *reply_ms = now;
  room_result = p->payload[2];
  room_members = p->payload[3];
  if (room_result == 6) {
    xSemaphoreTake(config_lock, portMAX_DELAY);
    if (cfg.room[0])
      config_revision++;
    cfg.room[0] = 0;
    xSemaphoreGive(config_lock);
    room_members = 0;
  }
}
static void publish(bool tx, bool paging, bool page_answered, unsigned level) {
  ic_status_t next;
  ic_app_status(&next);
  next.transmitting = tx;
  next.paging = paging;
  next.page_answered = page_answered;
  next.receiving = receiver.receiving;
  next.speaker = receiver.speaker;
  next.online = ic_online(&receiver, now_ms());
  next.rssi = ic_net_rssi();
  next.rx_packets = receiver.received;
  next.rx_lost = receiver.lost;
  next.underrun_samples = receiver.underrun_samples;
  next.drops = ic_net_drops() + receiver.overflow;
  next.volume = cfg.volume;
  next.mode = cfg.mode;
  next.group = cfg.group;
  next.channel = radio_ok ? ic_net_channel() : cfg.channel;
  next.wifi_connected = ic_net_connected();
  next.level = level;
  next.ap_enabled = ic_net_ap_active();
  next.updating = atomic_load(&update_requested);
  next.room_result = room_result;
  next.room_members = room_members;
  next.battery = atomic_load(&battery_percent);
  next.key_locked = atomic_load(&key_locked);
  next.mic_gain = extras.mic_gain;
  next.noise_mode = extras.noise_mode;
  next.audio_test_state = atomic_load(&audio_test_state);
  next.wifi_reconnects = wifi_reconnects;
  next.last_reconnect_ms = last_reconnect_ms;
  next.button_test_active = atomic_load(&button_test_active);
  next.button_test_mask = atomic_load(&button_test_mask);
  next.free_heap = esp_get_free_heap_size();
  next.largest_heap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  next.self = self_id;
  next.audio_ok = audio_ok;
  next.radio_ok = radio_ok;
  next.button_ok = button_ok;
  memcpy(next.room, cfg.room, 12);
  memcpy(next.history, cfg.history, sizeof(cfg.history));
  ic_net_ip(next.ip);
  ic_net_ap_name(next.ap_ssid);
  ic_net_ssid(next.sta_ssid);
  next.speaker_nick_valid = false;
  for (unsigned i = 0; i < IC_PEERS; i++)
    if (receiver.peers[i].id == receiver.speaker &&
        receiver.peers[i].nick_valid) {
      next.speaker_nick_valid = true;
      memcpy(next.speaker_nick, receiver.peers[i].nick, 192);
      break;
    }
  portENTER_CRITICAL(&status_lock);
  status = next;
  portEXIT_CRITICAL(&status_lock);
}
static void audio_worker(void *arg) {
  bool watched = esp_task_wdt_add(NULL) == ESP_OK;
  (void)arg;
  bool tx = false, gate = false, dirty = false;
  ic_page_t page = {.position = IC_PAGE_TONE_SAMPLES + 1};
  bool page_answered = false;
  uint32_t page_answered_until = 0;
  int32_t dc = 0;
  uint32_t hang = 0, hb = 0, nick_ms = 0, room_ms = 0, room_reply_ms = 0,
           save_ms = 0, tx_ms = 0;
  uint32_t meter_ms = 0;
  unsigned room_op = 1;
  int16_t *test_audio = NULL;
  size_t test_samples = 0;
  uint32_t wifi_down_since = 0;
  bool wifi_seen = false;
  int16_t pcm[IC_UDP_SAMPLES];
  ic_packet_t p;
  for (;;) {
    uint32_t now = now_ms();
    uint32_t restart = atomic_load(&restart_at);
    if (restart && (int32_t)(now - restart) >= 0)
      esp_restart();
    bool updating = atomic_load(&update_requested);
    if (cfg.mode != IC_DIRECT) {
      bool connected = ic_net_connected();
      if (connected) {
        if (wifi_seen && wifi_down_since) {
          wifi_reconnects++;
          last_reconnect_ms = now - wifi_down_since;
        }
        wifi_seen = true;
        wifi_down_since = 0;
      } else if (wifi_seen && !wifi_down_since)
        wifi_down_since = now ? now : 1;
    }
    if (atomic_load(&button_test_active) &&
        (atomic_load(&button_test_mask) == 7 ||
         (uint32_t)(now - atomic_load(&button_test_at)) >= 30000))
      atomic_store(&button_test_active, false);
    if (page_answered && (int32_t)(now - page_answered_until) >= 0)
      page_answered = false;
    (void)ic_page_advance(&page, now);
    bool paging = page.active && page.position < IC_PAGE_TONE_SAMPLES;
    unsigned audio_state = atomic_load(&audio_test_state);
    bool audio_test_busy = audio_state >= 1 && audio_state <= 3;
    bool ptt_wanted = atomic_load(&ptt_requested) &&
                      !atomic_load(&input_inhibited);
    if (ptt_wanted && page.active) {
      ic_page_stop(&page);
      page_answered = false;
    }
    bool wanted = (paging || ptt_wanted) &&
                  !atomic_load(&button_test_active) && !audio_test_busy &&
                  !updating && audio_ok && radio_ok;
    if (cfg.mode != IC_DIRECT && !ic_net_connected())
      wanted = false;
    if (cfg.mode == IC_WAN &&
        !(room_result <= 2 && (uint32_t)(now - room_reply_ms) < 10000))
      wanted = false;
    if (wanted && !tx) {
      ic_receiver_reset_audio(&receiver);
      send_packet(IC_AUDIO, IC_START, NULL, 0);
      tx = true;
      tx_ms = now;
      dc = 0;
      gate = false;
    }
    if (tx && (!wanted || (uint32_t)(now - tx_ms) >= 60000)) {
      /* Repeat END to recover one dropped control packet. */
      for (unsigned i = 0; i < 3; i++)
        send_packet(IC_AUDIO, IC_END, NULL, 0);
      tx = false;
      atomic_store(&ptt_requested, false);
      ic_receiver_reset_audio(&receiver);
      xQueueReset(packets);
    }
    if (!tx && !receiver.receiving && !updating && !restart) {
      ic_config_t pending;
      bool restart_config = false, apply_live = false, reset_extras = false;
      uint32_t request_ticket = 0;
      config_request_t request;
      if (xQueueReceive(configs, &request, 0) == pdTRUE) {
        request_ticket = request.ticket;
        if (!ic_config_revision_valid(request.revision, config_revision)) {
          save_completed(request_ticket, IC_SAVE_CONFLICT);
          atomic_store(&config_pending, false);
        } else {
          pending = request.value;
          restart_config = true;
          apply_live = !ic_config_requires_restart(&cfg, &pending);
        }
      } else {
        ic_command_t c;
        if (xQueueReceive(commands, &c, 0) == pdTRUE) {
          pending = cfg;
          switch (c.type) {
          case IC_CMD_MODE:
            pending.mode = (uint8_t)c.value;
            restart_config = true;
            break;
          case IC_CMD_CHANNEL:
            pending.channel = (uint8_t)c.value;
            restart_config = true;
            break;
          case IC_CMD_GROUP:
            pending.group = (uint8_t)c.value;
            restart_config = true;
            break;
          case IC_CMD_RESET:
            ic_config_defaults(&pending);
            restart_config = true;
            reset_extras = true;
            break;
          case IC_CMD_VOLUME:
            pending.volume = (uint8_t)c.value;
            if (c.value <= 100) {
              xSemaphoreTake(config_lock, portMAX_DELAY);
              cfg.volume = pending.volume;
              config_revision++;
              xSemaphoreGive(config_lock);
              bsp_audio_set_volume(cfg.volume);
              dirty = true;
            }
            break;
          case IC_CMD_ROOM:
            if (ic_valid_room(c.room) && c.value >= 1 && c.value <= 3) {
              if (c.value == 3 && cfg.mode == IC_WAN)
                for (unsigned i = 0; i < 3; i++)
                  ic_net_room(3, c.room);
              xSemaphoreTake(config_lock, portMAX_DELAY);
              ic_config_room_action(&cfg, c.room, c.value);
              config_revision++;
              xSemaphoreGive(config_lock);
              room_op = c.value;
              room_ms = 0;
              room_reply_ms = 0;
              room_result = c.value == 3 ? 6 : 255;
              if (c.value == 3)
                room_members = 0;
              dirty = true;
            }
            break;
          case IC_CMD_MIC_GAIN:
            if (c.value <= 2) {
              ic_extras_t change = extras;
              change.mic_gain = (uint8_t)c.value;
              if (ic_extras_save(&change) == ESP_OK)
                extras = change;
            }
            break;
          case IC_CMD_NOISE_MODE:
            if (c.value <= 2) {
              ic_extras_t change = extras;
              change.noise_mode = (uint8_t)c.value;
              if (ic_extras_save(&change) == ESP_OK)
                extras = change;
            }
            break;
          case IC_CMD_PAGE:
            if (!updating && audio_ok && radio_ok &&
                !atomic_load(&button_test_active) && !audio_test_busy &&
                (cfg.mode == IC_DIRECT || ic_net_connected()) &&
                (cfg.mode != IC_WAN ||
                 (room_result <= 2 &&
                  (uint32_t)(now - room_reply_ms) < 10000))) {
              if (page.active) {
                ic_page_stop(&page);
                page_answered = false;
                ESP_LOGI(TAG, "Paging cancelled");
              } else {
                ic_page_start(&page, now);
                page_answered = false;
                ESP_LOGI(TAG, "Paging current channel/room every 2 seconds");
              }
            }
            break;
          default:
            break;
          }
        }
      }
      if (restart_config && ic_config_valid(&pending)) {
        if (ic_config_save(&pending) == ESP_OK) {
          if (reset_extras) {
            ic_extras_t defaults;
            ic_extras_defaults(&defaults);
            if (ic_extras_save(&defaults) == ESP_OK)
              extras = defaults;
          }
          dirty = false;
          xSemaphoreTake(config_lock, portMAX_DELAY);
          config_revision++;
          if (apply_live)
            cfg = pending;
          xSemaphoreGive(config_lock);
          if (apply_live) {
            atomic_store(&screen_timeout, cfg.screen_seconds);
            bsp_audio_set_volume(cfg.volume);
            nick_ms = 0;
          } else
            ic_app_restart();
          if (request_ticket)
            save_completed(request_ticket, IC_SAVE_OK);
        } else {
          if (request_ticket)
            save_completed(request_ticket, IC_SAVE_FAILED);
          ESP_LOGE(TAG,
                   "Configuration save failed; retaining current settings");
        }
        if (request_ticket)
          atomic_store(&config_pending, false);
      }
      if (dirty && (uint32_t)(now - save_ms) > 1000) {
        if (ic_config_save(&cfg) == ESP_OK)
          dirty = false;
        save_ms = now;
      }
    }
    while (xQueueReceive(packets, &p, 0) == pdTRUE) {
      if (p.type == IC_ROOM) {
        if (!updating) {
          room_reply(&p, now, &room_reply_ms);
          if (room_result <= 2)
            room_op = 1;
          if (room_result == 6)
            dirty = true;
        }
        continue;
      }
      if (updating ||
          !ic_accept(&p, self_id, cfg.mode, cfg.group, !!cfg.pin[0]) ||
          !ic_net_decrypt(&p))
        continue;
      if (page.active && p.type == IC_AUDIO &&
          ((p.flags & IC_START) || p.samples)) {
        /* Any matching peer talk-start answers the page, including packets
         * received in the silent interval between paging tones. */
        ic_page_stop(&page);
        page_answered = true;
        page_answered_until = now + 3000;
        ESP_LOGI(TAG, "Paging answered by peer %06lX",
                 (unsigned long)(p.sender & 0xffffff));
      }
      if (tx) {
        /* The packet is not queued for playback until our transmit END. */
        continue;
      }
      ic_receiver_push(&receiver, &p, now);
    }
    if (cfg.mode == IC_WAN && cfg.room[0] && ic_net_connected() && !updating) {
      if (!room_ms || (uint32_t)(now - room_ms) > 3000) {
        if (room_result == 3)
          room_op = 2; /* original relay self-heal after room removal */
        ic_net_room((uint8_t)room_op, cfg.room);
        room_ms = now;
      }
      if (room_reply_ms && (uint32_t)(now - room_reply_ms) > 10000) {
        room_result = 255;
        room_members = 0;
      }
    }
    if (radio_ok && !updating && (uint32_t)(now - hb) >= 2000) {
      send_packet(IC_PRESENCE, 0, NULL, 0);
      hb = now;
    }
    if (radio_ok && !tx && !updating && (uint32_t)(now - nick_ms) >= 20000) {
      send_nickname();
      nick_ms = now;
    }
    unsigned level = 0;
    size_t n = cfg.mode == IC_DIRECT ? IC_DIRECT_SAMPLES : IC_UDP_SAMPLES;
    unsigned test_state = atomic_load(&audio_test_state);
    if (test_state == 1) {
      if (tx || receiver.receiving || updating)
        atomic_store(&audio_test_state, 5);
      else {
        test_audio = malloc(IC_RATE * sizeof(*test_audio) / 2);
        test_samples = 0;
        atomic_store(&audio_test_state, test_audio ? 2 : 5);
      }
      test_state = atomic_load(&audio_test_state);
    }
    if ((test_state == 2 || test_state == 3) &&
        (updating || receiver.receiving || !audio_ok)) {
      free(test_audio);
      test_audio = NULL;
      atomic_store(&audio_test_state, 5);
      test_state = 5;
    }
    if (audio_ok && !updating) {
      /* One owner performs both I/O directions. Read drains continuously so
       * a PTT press can never transmit DMA samples left from idle time. */
      if (bsp_audio_read(pcm, n * 2) != ESP_OK) {
        audio_ok = false;
        memset(pcm, 0, n * sizeof(*pcm));
        ESP_LOGE(TAG, "PCM capture failed");
        if (test_state == 2 || test_state == 3) {
          free(test_audio);
          test_audio = NULL;
          atomic_store(&audio_test_state, 5);
        }
      } else if (test_state == 2) {
        size_t take =
            n < IC_RATE / 2 - test_samples ? n : IC_RATE / 2 - test_samples;
        memcpy(test_audio + test_samples, pcm, take * sizeof(*pcm));
        test_samples += take;
        memset(pcm, 0, n * sizeof(*pcm));
        if (test_samples == IC_RATE / 2) {
          test_samples = 0;
          atomic_store(&audio_test_state, 3);
        }
      } else if (test_state == 3) {
        size_t take =
            n < IC_RATE / 2 - test_samples ? n : IC_RATE / 2 - test_samples;
        memcpy(pcm, test_audio + test_samples, take * sizeof(*pcm));
        if (take < n)
          memset(pcm + take, 0, (n - take) * sizeof(*pcm));
        test_samples += take;
      } else if (tx && page.position < IC_PAGE_TONE_SAMPLES) {
        size_t tone_samples =
            ic_page_tone_fill(pcm, n, &page.position);
        if (tone_samples < n)
          memset(pcm + tone_samples, 0, (n - tone_samples) * sizeof(*pcm));
        if (!send_packet(IC_AUDIO, 0, pcm, n))
          receiver.overflow++;
      } else if (tx) {
        ic_process_mic_tuned(pcm, n, &dc, &gate, &hang, now, extras.mic_gain,
                             extras.noise_mode);
        for (size_t i = 0; i < n; i++)
          level += (unsigned)(pcm[i] < 0 ? -(int)pcm[i] : pcm[i]);
        level /= (unsigned)n;
        if (atomic_load(&ptt_requested)) {
          if (!send_packet(IC_AUDIO, 0, pcm, n))
            receiver.overflow++;
        }
      }
      if (tx)
        memset(pcm, 0, n * 2);
      else if (test_state != 2 && test_state != 3)
        ic_receiver_play(&receiver, pcm, n, now);
      if (bsp_audio_write(pcm, n * 2) != ESP_OK) {
        audio_ok = false;
        ESP_LOGE(TAG, "PCM playback failed");
        if (test_state == 2 || test_state == 3) {
          free(test_audio);
          test_audio = NULL;
          atomic_store(&audio_test_state, 5);
        }
      } else if (test_state == 3 && test_samples == IC_RATE / 2) {
        free(test_audio);
        test_audio = NULL;
        test_samples = 0;
        atomic_store(&audio_test_state, 4);
      }
    } else {
      ic_receiver_reset_audio(&receiver);
      vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (audio_ok)
      atomic_store(&audio_tick, now_ms());
    if (watched)
      (void)esp_task_wdt_reset();
    atomic_store(&update_idle, updating);
    if ((uint32_t)(now - meter_ms) >= 100) {
      publish(tx, page.active, page_answered, level);
      meter_ms = now;
    }
    /* I2S reads/writes may both return immediately with DMA headroom. */
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}
void app_main(void) {
  ESP_LOGI(TAG,
           "Passport Intercom v1; migrated from esp32s3_intercom v4 protocol");
  esp_ota_img_states_t state;
  const esp_partition_t *running = esp_ota_get_running_partition();
  pending_verify = running &&
                   esp_ota_get_state_partition(running, &state) == ESP_OK &&
                   state == ESP_OTA_IMG_PENDING_VERIFY;
  bool watched = esp_task_wdt_add(NULL) == ESP_OK;
  esp_err_t e = nvs_flash_init();
  if (e != ESP_OK) {
    ESP_LOGE(TAG, "NVS unavailable (%s); no automatic erase",
             esp_err_to_name(e));
    boot_failure();
    return;
  }
  e = ic_config_load(&cfg);
  if (e != ESP_OK) {
    ESP_LOGE(TAG, "Invalid/unreadable settings (%s); defaults in RAM",
             esp_err_to_name(e));
  }
  if (cfg.admin_password[0] || cfg.admin_setup_required || cfg.ap_password[0] || cfg.ap_enabled) {
    memset(cfg.admin_password, 0, sizeof(cfg.admin_password));
    memset(cfg.ap_password, 0, sizeof(cfg.ap_password));
    cfg.admin_setup_required = 0;
    cfg.ap_enabled = 0;
    if (ic_config_save(&cfg) != ESP_OK)
      ESP_LOGW(TAG, "Could not clear legacy web password settings");
  }  e = ic_extras_load(&extras);
  if (e != ESP_OK)
    ESP_LOGW(TAG, "Extras unavailable (%s); defaults in RAM",
             esp_err_to_name(e));
  atomic_store(&screen_timeout, cfg.screen_seconds);
  config_lock = xSemaphoreCreateMutex();
  inputs = xQueueCreate(16, sizeof(input_t));
  commands = xQueueCreate(8, sizeof(ic_command_t));
  configs = xQueueCreate(1, sizeof(config_request_t));
  packets = xQueueCreate(8, sizeof(ic_packet_t));
  if (!config_lock || !inputs || !commands || !configs || !packets) {
    ESP_LOGE(TAG, "Queue allocation failed");
    boot_failure();
    return;
  }
  if (bsp_display_init() != ESP_OK || !bsp_lvgl_init()) {
    ESP_LOGE(TAG, "Display unavailable");
    boot_failure();
    return;
  }
  if (bsp_lvgl_lock(1000)) {
    ic_ui_init();
    bsp_lvgl_unlock();
  } else {
    boot_failure();
    return;
  }
  bsp_display_backlight(70);
  uint8_t mac[6];
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
  self_id = ((uint32_t)(mac[3] & 15) << 16) | ((uint32_t)mac[4] << 8) | mac[5];
  radio_ok = ic_net_init(&cfg, packets, self_id) == ESP_OK;
  /* Allocate radio first; audio is never a prerequisite for provisioning. */
  audio_ok = bsp_audio_init() == ESP_OK &&
             bsp_audio_set_format(IC_RATE, 16, 1) == ESP_OK;
  if (audio_ok)
    bsp_audio_set_volume(cfg.volume);
  button_ok = bsp_button_init(on_key, NULL) == ESP_OK;
  status.room_result = 255;
  status.battery = -1;
  if (radio_ok)
    ic_web_start();
  if (xTaskCreate(audio_worker, "ic_audio", 8192, NULL, 5, NULL) != pdPASS) {
    ESP_LOGE(TAG, "Audio task allocation failed");
    boot_failure();
    return;
  }
  atomic_store(&ready, true);
  bool battery_ok = bsp_battery_init() == ESP_OK;
  uint32_t activity = now_ms(), battery_at = 0, low_reminder_at = 0,
           boot_started = now_ms();
  bool asleep = false;
  input_t in;
  for (;;) {
    uint32_t now = now_ms();
    while (xQueueReceive(inputs, &in, 0) == pdTRUE) {
      activity = now;
      if (asleep) {
        bsp_display_backlight(70);
        asleep = false;
      }
      if (atomic_load(&button_test_active))
        continue;
      if (in.btn == BSP_BTN_DOWN && in.ev == BSP_BTN_LONG &&
          !ic_ui_settings()) {
        bool locked = !atomic_load(&key_locked);
        atomic_store(&key_locked, locked);
        atomic_store(&ptt_requested, false);
        atomic_store(&input_inhibited, locked || atomic_load(&restart_at) != 0);
        continue;
      }
      if (atomic_load(&key_locked))
        continue;
      bool settings = false;
      if (bsp_lvgl_lock(100)) {
        settings = ic_ui_key(in.btn, in.ev);
        bsp_lvgl_unlock();
      }
      atomic_store(&input_inhibited, settings || atomic_load(&restart_at) != 0);
      if (settings)
        atomic_store(&ptt_requested, false);
      if (!settings && in.ev == BSP_BTN_CLICK && in.btn != BSP_BTN_OK) {
        ic_status_t s;
        ic_app_status(&s);
        unsigned vol = in.btn == BSP_BTN_UP
                           ? (s.volume > 95 ? 100 : s.volume + 5)
                           : (s.volume < 5 ? 0 : s.volume - 5);
        ic_command_t c = {.type = IC_CMD_VOLUME, .value = vol};
        ic_app_command(&c);
      }
    }
    ic_status_t s;
    ic_app_status(&s);
    if (s.transmitting || s.receiving || s.updating) {
      activity = now;
      if (asleep) {
        bsp_display_backlight(70);
        asleep = false;
      }
    }
    if (battery_ok && (uint32_t)(now - battery_at) >= 5000) {
      int percent = bsp_battery_soc(),
          previous = atomic_exchange(&battery_percent, percent);
      if (percent >= 0 && percent <= 15 &&
          (previous > 15 || previous < 0 ||
           (uint32_t)(now - low_reminder_at) >= 300000)) {
        activity = now;
        low_reminder_at = now;
        if (asleep) {
          bsp_display_backlight(70);
          asleep = false;
        }
      }
      battery_at = now;
    }
    unsigned timeout = atomic_load(&screen_timeout);
    if (!asleep && timeout && (uint32_t)(now - activity) > timeout * 1000u) {
      bsp_display_backlight(0);
      asleep = true;
    }
    if (!asleep && bsp_lvgl_lock(100)) {
      ic_ui_refresh(&s);
      bsp_lvgl_unlock();
    }
    uint32_t audio_progress = atomic_load(&audio_tick),
             network_progress = ic_net_health_tick();
    uint32_t health_now = now_ms();
    if (pending_verify) {
      if (!audio_ok || !radio_ok || !button_ok)
        boot_failure();
      else if (ic_boot_healthy(health_now, boot_started, audio_progress,
                               network_progress, true)) {
        e = esp_ota_mark_app_valid_cancel_rollback();
        if (e == ESP_OK) {
          pending_verify = false;
          ESP_LOGI(TAG, "OTA startup health confirmed");
        } else {
          ESP_LOGE(TAG, "OTA confirmation failed: %s", esp_err_to_name(e));
          boot_failure();
        }
      } else if ((uint32_t)(now - boot_started) >= 10000)
        boot_failure();
    }
    if (watched)
      (void)esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
