#include "intercom_runtime.h"
void ic_page_start(ic_page_t *p, uint32_t now) {
  if (!p)
    return;
  p->active = true;
  p->position = 0;
  p->next_ms = now + IC_PAGE_INTERVAL_MS;
}
void ic_page_stop(ic_page_t *p) {
  if (!p)
    return;
  p->active = false;
  p->position = IC_PAGE_TONE_SAMPLES + 1;
  p->next_ms = 0;
}
bool ic_page_advance(ic_page_t *p, uint32_t now) {
  if (!p || !p->active || p->position < IC_PAGE_TONE_SAMPLES ||
      (int32_t)(now - p->next_ms) < 0)
    return false;
  p->position = 0;
  p->next_ms = now + IC_PAGE_INTERVAL_MS;
  return true;
}
void ic_wifi_failed(ic_wifi_policy_t *p, unsigned i, uint32_t now) {
  if (i >= IC_WIFI_SLOTS)
    return;
  if (p->failures[i] < 5)
    p->failures[i]++;
  p->retry_at[i] = now + (2000u << (p->failures[i] - 1));
}
void ic_wifi_succeeded(ic_wifi_policy_t *p, unsigned i) {
  if (i < IC_WIFI_SLOTS) {
    p->failures[i] = 0;
    p->retry_at[i] = 0;
  }
}
int ic_wifi_choose(const ic_wifi_policy_t *p, const int rssi[IC_WIFI_SLOTS],
                   unsigned count, uint32_t now) {
  int chosen = -1;
  for (unsigned i = 0; i < count && i < IC_WIFI_SLOTS; i++) {
    if (rssi[i] <= -128 ||
        (p->failures[i] && (int32_t)(now - p->retry_at[i]) < 0))
      continue;
    if (chosen < 0 || p->failures[i] < p->failures[chosen] ||
        (p->failures[i] == p->failures[chosen] && rssi[i] > rssi[chosen]))
      chosen = (int)i;
  }
  return chosen;
}
bool ic_wifi_ap_should_enable(bool connected, bool has_saved_wifi,
                              bool ap_active, uint32_t now,
                              uint32_t disconnected_since) {
  if (connected)
    return false;
  if (ap_active || !has_saved_wifi)
    return true;
  return (uint32_t)(now - disconnected_since) >= 30000u;
}
bool ic_boot_healthy(uint32_t now, uint32_t started, uint32_t audio_tick,
                     uint32_t network_tick, bool ok) {
  return ok && (uint32_t)(now - started) >= 5000 &&
         (uint32_t)(now - audio_tick) < 1000 &&
         (uint32_t)(now - network_tick) < 1000;
}
size_t ic_page_tone_fill(int16_t *samples, size_t capacity, size_t *position) {
  static const int16_t tone_500[32] = {
      0,    490,  957,  1380,  1768,  2079,  2309,  2452,
      2500, 2452, 2309, 2079,  1768,  1380,  957,   490,
      0,   -490, -957, -1380, -1768, -2079, -2309, -2452,
      -2500, -2452, -2309, -2079, -1768, -1380, -957, -490};
  static const int16_t tone_1000[16] = {
      0,  957, 1768, 2309, 2500, 2309, 1768, 957,
      0, -957, -1768, -2309, -2500, -2309, -1768, -957};
  if (!samples || !position || *position >= IC_PAGE_TONE_SAMPLES)
    return 0;
  size_t count = IC_PAGE_TONE_SAMPLES - *position;
  if (count > capacity)
    count = capacity;
  for (size_t i = 0; i < count; i++) {
    size_t at = (*position)++;
    bool on = (at < 2000) || (at >= 2800 && at < 4800);
    if (!on) {
      samples[i] = 0;
      continue;
    }
    size_t phase = at & 31u;
    int32_t mixed = (int32_t)tone_500[phase] + tone_1000[phase & 15u];
    samples[i] = (int16_t)(mixed * 2);
  }
  return count;
}
