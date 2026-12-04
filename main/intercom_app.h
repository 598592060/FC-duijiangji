#pragma once
#include "intercom_config.h"
typedef enum {
  IC_CMD_MODE,
  IC_CMD_CHANNEL,
  IC_CMD_GROUP,
  IC_CMD_ROOM,
  IC_CMD_CONFIG,
  IC_CMD_RESET,
  IC_CMD_VOLUME,
  IC_CMD_MIC_GAIN,
  IC_CMD_NOISE_MODE,
  IC_CMD_PAGE
} ic_command_type_t;
typedef struct {
  ic_command_type_t type;
  unsigned value;
  char room[12];
} ic_command_t;
typedef struct {
  uint32_t self, speaker, rx_packets, rx_lost, underrun_samples, drops,
      free_heap, largest_heap;
  unsigned online, volume, mode, channel, group, room_members, room_result,
      level;
  int rssi, battery;
  bool transmitting, receiving, wifi_connected, audio_ok, radio_ok, button_ok,
      ap_enabled, updating, paging, page_answered;
  char ip[16], ap_ssid[33], room[12], history[6][12];
  char sta_ssid[33];
  unsigned button_test_mask;
  bool button_test_active;
  bool key_locked;
  unsigned mic_gain, noise_mode;
  unsigned audio_test_state;
  unsigned wifi_reconnects, last_reconnect_ms;
  uint8_t speaker_nick[192];
  bool speaker_nick_valid;
} ic_status_t;
void ic_app_status(ic_status_t *status);
bool ic_app_config(ic_config_t *config);
bool ic_app_command(const ic_command_t *command);
enum {
  IC_SAVE_NONE,
  IC_SAVE_PENDING,
  IC_SAVE_OK,
  IC_SAVE_FAILED,
  IC_SAVE_CONFLICT
};
bool ic_app_config_snapshot(ic_config_t *config, uint32_t *revision);
bool ic_app_set_config(const ic_config_t *config, uint32_t revision,
                       uint32_t *ticket);
void ic_app_save_result(uint32_t *ticket, unsigned *result);
bool ic_app_update_begin(void);
void ic_app_update_end(bool restart);
void ic_app_restart(void);
bool ic_app_button_test_begin(void);
bool ic_app_audio_test_begin(void);
unsigned ic_app_random_room(void);
void ic_ui_init(void);
void ic_ui_refresh(const ic_status_t *status);
/* UI input returns true while in settings, inhibiting PTT. */
bool ic_ui_key(unsigned button, unsigned event);
bool ic_ui_settings(void);
void ic_web_start(void);
