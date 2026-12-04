#pragma once
#include "intercom_app.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
esp_err_t ic_net_init(const ic_config_t *cfg, QueueHandle_t rx_queue, uint32_t self);
bool ic_net_connected(void);
bool ic_net_ap_active(void);
uint32_t ic_net_health_tick(void);
void ic_net_ip(char out[16]);
unsigned ic_net_channel(void);
unsigned ic_net_drops(void);
int ic_net_rssi(void);
void ic_net_tick(uint32_t now);
void ic_net_receive(void);
bool ic_net_send(ic_packet_t *packet, bool encrypt);
bool ic_net_decrypt(ic_packet_t *packet);
bool ic_net_room(uint8_t op, const char *room);
void ic_net_ap_name(char out[33]);
void ic_net_ssid(char out[33]);
#define IC_SCAN_MAX 40
typedef struct { char ssid[33]; int rssi; bool open; } ic_scan_entry_t;
typedef struct { unsigned state,count; ic_scan_entry_t entries[IC_SCAN_MAX]; } ic_scan_result_t;
bool ic_net_scan_begin(void);
void ic_net_scan_result(ic_scan_result_t *result);
