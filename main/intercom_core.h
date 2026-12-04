#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* v4 wire compatibility with the supplied esp32s3_intercom sketch.
 * Sequence/sample counts and PCM are little endian; sender is 3-byte big
 * endian. */
enum {
  IC_AUDIO = 1,
  IC_PRESENCE = 2,
  IC_NICK = 3,
  IC_ROOM = 4,
  IC_NICK_TEXT = 5
};
enum { IC_ENCRYPTED = 1, IC_START = 2, IC_END = 4 };
enum { IC_DIRECT = 0, IC_LAN = 1, IC_WAN = 2 };
#define IC_RATE 16000
#define IC_DIRECT_SAMPLES 100
#define IC_UDP_SAMPLES 320
#define IC_MAX_SAMPLES 400
#define IC_HEADER_NOW 9
#define IC_HEADER_UDP 13
#define IC_MAX_PACKET (IC_HEADER_UDP + IC_MAX_SAMPLES * 2)
#define IC_RING_SAMPLES 8000
#define IC_JITTER_SAMPLES 2400
#define IC_PEERS 8

typedef struct {
  uint8_t type, flags, group;
  uint16_t sequence, samples;
  uint32_t sender;
  size_t payload_bytes;
  uint8_t payload[IC_MAX_SAMPLES * 2];
} ic_packet_t;
typedef struct {
  uint32_t id, last_ms;
  uint16_t sequence;
  bool sequence_seen;
  uint8_t nick[192];
  bool nick_valid;
} ic_peer_t;
typedef struct {
  int16_t ring[IC_RING_SAMPLES];
  size_t head, count;
  bool receiving, playing, ended;
  uint32_t speaker, last_audio_ms;
  uint32_t received, lost, overflow, underrun_samples;
  ic_peer_t peers[IC_PEERS];
} ic_receiver_t;

size_t ic_encode(uint8_t *out, size_t capacity, bool udp,
                 const ic_packet_t *packet);
bool ic_decode(ic_packet_t *packet, bool udp, const uint8_t *wire,
               size_t length);
bool ic_accept(const ic_packet_t *packet, uint32_t self, uint8_t mode,
               uint8_t group, bool encrypted);
void ic_receiver_reset_audio(ic_receiver_t *r);
void ic_receiver_push(ic_receiver_t *r, const ic_packet_t *packet,
                      uint32_t now_ms);
size_t ic_receiver_play(ic_receiver_t *r, int16_t *out, size_t samples,
                        uint32_t now_ms);
unsigned ic_online(const ic_receiver_t *r, uint32_t now_ms);
unsigned ic_loss_percent(const ic_receiver_t *r);
bool ic_valid_pin(const char *pin);
bool ic_valid_room(const char *room);
void ic_room_history_add(char history[6][12], const char *room);
void ic_process_mic(int16_t *pcm, size_t n, int32_t *dc, bool *gate,
                    uint32_t *hang, uint32_t now);
void ic_process_mic_tuned(int16_t *pcm, size_t n, int32_t *dc, bool *gate,
                          uint32_t *hang, uint32_t now, unsigned gain,
                          unsigned noise_mode);
