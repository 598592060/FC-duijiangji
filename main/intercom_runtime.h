#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define IC_WIFI_SLOTS 8
#define IC_PAGE_TONE_SAMPLES 6400u
#define IC_PAGE_INTERVAL_MS 2000u
typedef struct {
  bool active;
  size_t position;
  uint32_t next_ms;
} ic_page_t;
void ic_page_start(ic_page_t *page, uint32_t now_ms);
void ic_page_stop(ic_page_t *page);
bool ic_page_advance(ic_page_t *page, uint32_t now_ms);
typedef struct { uint32_t retry_at[IC_WIFI_SLOTS]; uint8_t failures[IC_WIFI_SLOTS]; } ic_wifi_policy_t;
void ic_wifi_failed(ic_wifi_policy_t *policy,unsigned index,uint32_t now);
void ic_wifi_succeeded(ic_wifi_policy_t *policy,unsigned index);
int ic_wifi_choose(const ic_wifi_policy_t *policy,const int rssi[IC_WIFI_SLOTS],unsigned count,uint32_t now);
bool ic_wifi_ap_should_enable(bool connected, bool has_saved_wifi,
                              bool ap_active, uint32_t now,
                              uint32_t disconnected_since);
/* Local hardware/task acceptance only; an unreachable router or relay is not a boot failure. */
bool ic_boot_healthy(uint32_t now,uint32_t started,uint32_t audio_tick,uint32_t network_tick,bool hardware_ok);
size_t ic_page_tone_fill(int16_t *samples, size_t capacity, size_t *position);
