#include "intercom_core.h"
#include <string.h>

static uint16_t read16(const uint8_t *p) {
  return p[0] | ((uint16_t)p[1] << 8);
}
static void write16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}
size_t ic_encode(uint8_t *out, size_t capacity, bool udp,
                 const ic_packet_t *p) {
  size_t h = udp ? IC_HEADER_UDP : IC_HEADER_NOW;
  size_t payload = p->payload_bytes;
  if (!out || payload > sizeof(p->payload) || capacity < h + payload ||
      p->sender > 0xffffff)
    return 0;
  if (!udp && (p->samples > 255 || h + payload > 250))
    return 0;
  size_t o = 0;
  if (udp) {
    out[0] = 'I';
    out[1] = 'C';
    out[2] = 4;
    o = 3;
  }
  out[o] = p->type;
  out[o + 1] = p->flags;
  write16(out + o + 2, p->sequence);
  out[o + 4] = (uint8_t)(p->sender >> 16);
  out[o + 5] = (uint8_t)(p->sender >> 8);
  out[o + 6] = (uint8_t)p->sender;
  out[o + 7] = p->group;
  if (udp)
    write16(out + o + 8, p->samples);
  else
    out[o + 8] = (uint8_t)p->samples;
  memcpy(out + h, p->payload, payload);
  return h + payload;
}
bool ic_decode(ic_packet_t *p, bool udp, const uint8_t *wire, size_t n) {
  size_t h = udp ? IC_HEADER_UDP : IC_HEADER_NOW, o = udp ? 3 : 0;
  if (!p || !wire || n < h || n > h + sizeof(p->payload) || (!udp && n > 250))
    return false;
  if (udp && (wire[0] != 'I' || wire[1] != 'C' || wire[2] != 4))
    return false;
  memset(p, 0, sizeof(*p));
  p->type = wire[o];
  p->flags = wire[o + 1];
  p->sequence = read16(wire + o + 2);
  p->sender = ((uint32_t)wire[o + 4] << 16) | ((uint32_t)wire[o + 5] << 8) |
              wire[o + 6];
  p->group = wire[o + 7];
  p->samples = udp ? read16(wire + o + 8) : wire[o + 8];
  p->payload_bytes = n - h;
  if (p->type < IC_AUDIO || p->type > IC_NICK_TEXT || (p->flags & ~7u))
    return false;
  if (p->type == IC_AUDIO || p->type == IC_PRESENCE) {
    if (p->samples > (udp ? IC_MAX_SAMPLES : IC_DIRECT_SAMPLES))
      return false;
    size_t wanted = (size_t)p->samples * 2;
    if (p->flags & IC_ENCRYPTED)
      wanted = (wanted + 15) & ~(size_t)15;
    /* Legacy UDP encrypts only complete AES blocks, without padding. */
    if (udp && (p->flags & IC_ENCRYPTED))
      wanted = (size_t)p->samples * 2;
    if (p->payload_bytes != wanted || (p->type == IC_PRESENCE && p->samples))
      return false;
  } else if (p->type == IC_NICK && p->payload_bytes != 192)
    return false;
  else if (p->type == IC_ROOM &&
           (!udp || p->payload_bytes < 4 || p->payload_bytes > 16))
    return false;
  else if (p->type == IC_NICK_TEXT && (!udp || p->payload_bytes > 32))
    return false;
  memcpy(p->payload, wire + h, p->payload_bytes);
  return true;
}
bool ic_accept(const ic_packet_t *p, uint32_t self, uint8_t mode, uint8_t group,
               bool encrypted) {
  if (!p->sender || p->sender == self || p->type == IC_ROOM)
    return false;
  if (mode == IC_LAN && group && group != p->group)
    return false;
  return !!(p->flags & IC_ENCRYPTED) == encrypted;
}
void ic_receiver_reset_audio(ic_receiver_t *r) {
  r->head = r->count = 0;
  r->receiving = r->playing = r->ended = false;
  r->speaker = 0;
}
static ic_peer_t *peer_slot(ic_receiver_t *r, uint32_t id, uint32_t now) {
  ic_peer_t *old = &r->peers[0];
  for (unsigned i = 0; i < IC_PEERS; i++) {
    ic_peer_t *p = &r->peers[i];
    if (p->id == id) {
      if ((uint32_t)(now - p->last_ms) >= 6000) {
        /* A rebooted peer starts at zero; expiry opens a new sequence epoch. */
        memset(p, 0, sizeof(*p));
        p->id = id;
      }
      return p;
    }
    if (!p->id) {
      old = p;
      break;
    }
    if ((uint32_t)(now - p->last_ms) > (uint32_t)(now - old->last_ms))
      old = p;
  }
  memset(old, 0, sizeof(*old));
  old->id = id;
  return old;
}
void ic_receiver_push(ic_receiver_t *r, const ic_packet_t *p, uint32_t now) {
  ic_peer_t *peer = peer_slot(r, p->sender, now);
  if (peer->sequence_seen) {
    uint16_t delta = (uint16_t)(p->sequence - peer->sequence);
    if (!delta || delta > 32768)
      return; /* duplicate/out-of-order */
    /* Legacy heartbeats and nickname packets share the sequence counter;
     * gaps are an estimate, not a measurement of audio-only loss. */
    if (p->type == IC_AUDIO && delta > 1 && delta <= 100)
      r->lost += delta - 1;
  }
  peer->last_ms = now;
  peer->sequence = p->sequence;
  peer->sequence_seen = true;
  if (p->type == IC_NICK) {
    memcpy(peer->nick, p->payload, 192);
    peer->nick_valid = true;
    return;
  }
  if (p->type != IC_AUDIO)
    return;
  r->received++;
  if (r->receiving && r->speaker != p->sender &&
      (uint32_t)(now - r->last_audio_ms) <= 500)
    return;
  if ((p->flags & IC_START) || (!r->receiving && p->samples)) {
    ic_receiver_reset_audio(r);
    r->speaker = p->sender;
    r->receiving = true;
  }
  if (!r->receiving || r->speaker != p->sender)
    return; /* first speaker owns half-duplex RX */
  r->last_audio_ms = now;
  for (size_t i = 0; i < p->samples; i++) {
    if (r->count == IC_RING_SAMPLES) {
      r->head = (r->head + 1) % IC_RING_SAMPLES;
      r->count--;
      r->overflow++;
    }
    size_t tail = (r->head + r->count) % IC_RING_SAMPLES;
    r->ring[tail] = (int16_t)read16(p->payload + i * 2);
    r->count++;
  }
  if (p->flags & IC_END)
    r->ended = true;
}
size_t ic_receiver_play(ic_receiver_t *r, int16_t *out, size_t n,
                        uint32_t now) {
  memset(out, 0, n * sizeof(*out));
  if (!r->receiving)
    return 0;
  bool expired = (uint32_t)(now - r->last_audio_ms) > 500;
  if (!r->playing && (r->count >= IC_JITTER_SAMPLES || r->ended || expired))
    r->playing = true;
  size_t take = r->playing ? (r->count < n ? r->count : n) : 0;
  if (r->playing && take < n && !r->ended && !expired)
    r->underrun_samples += (uint32_t)(n - take);
  for (size_t i = 0; i < take; i++) {
    out[i] = r->ring[r->head];
    r->head = (r->head + 1) % IC_RING_SAMPLES;
  }
  r->count -= take;
  if (!r->count && (r->ended || expired))
    ic_receiver_reset_audio(r);
  return take;
}
unsigned ic_online(const ic_receiver_t *r, uint32_t now) {
  unsigned n = 1;
  for (unsigned i = 0; i < IC_PEERS; i++)
    if (r->peers[i].id && (uint32_t)(now - r->peers[i].last_ms) < 6000)
      n++;
  return n;
}
unsigned ic_loss_percent(const ic_receiver_t *r) {
  uint32_t total = r->received + r->lost;
  return total ? (unsigned)((uint64_t)r->lost * 100 / total) : 0;
}
bool ic_valid_pin(const char *p) {
  if (!p)
    return false;
  size_t n = strlen(p);
  if (!n)
    return true;
  if (n < 8 || n > 10)
    return false;
  for (size_t i = 0; i < n; i++)
    if (p[i] < '0' || p[i] > '9')
      return false;
  return true;
}
bool ic_valid_room(const char *p) {
  if (!p)
    return false;
  size_t n = strlen(p);
  if (n < 6 || n > 11)
    return false;
  for (size_t i = 0; i < n; i++)
    if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'A' && p[i] <= 'Z') ||
          (p[i] >= 'a' && p[i] <= 'z')))
      return false;
  return true;
}
void ic_room_history_add(char history[6][12], const char *room) {
  if (!ic_valid_room(room))
    return;
  size_t pos = 5;
  for (size_t i = 0; i < 6; i++)
    if (!strcmp(history[i], room)) {
      pos = i;
      break;
    }
  for (size_t i = pos; i > 0; i--)
    memcpy(history[i], history[i - 1], 12);
  memset(history[0], 0, 12);
  memcpy(history[0], room, strlen(room));
}
void ic_process_mic_tuned(int16_t *pcm, size_t n, int32_t *dc, bool *gate,
                          uint32_t *hang, uint32_t now, unsigned gain,
                          unsigned noise_mode) {
  uint64_t energy = 0;
  for (size_t i = 0; i < n; i++) {
    *dc += ((int32_t)pcm[i] - *dc) / 128;
    int32_t v = (int32_t)pcm[i] - *dc;
    if (v > 32767)
      v = 32767;
    if (v < -32768)
      v = -32768;
    pcm[i] = (int16_t)v;
    energy += (uint32_t)(v < 0 ? -v : v);
  }
  unsigned average = n ? (unsigned)(energy / n) : 0;
  unsigned open = noise_mode == 2 ? 90 : 45, close = noise_mode == 2 ? 40 : 20;
  if (!noise_mode || average >= open) {
    *gate = true;
    *hang = now;
  } else if (average < close && (uint32_t)(now - *hang) > 300)
    *gate = false;
  if (!*gate)
    memset(pcm, 0, n * sizeof(*pcm));
  else if (gain)
    for (size_t i = 0; i < n; i++) {
      int32_t v = (int32_t)pcm[i] * (gain == 1 ? 3 : 2) / (gain == 1 ? 2 : 1);
      pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}
void ic_process_mic(int16_t *pcm, size_t n, int32_t *dc, bool *gate,
                    uint32_t *hang, uint32_t now) {
  ic_process_mic_tuned(pcm, n, dc, gate, hang, now, 0, 1);
}
