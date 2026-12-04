#include "intercom_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ic_packet_t audio(unsigned seq, unsigned flags, unsigned n) {
  ic_packet_t p = {.type = IC_AUDIO,
                   .sender = 0xabcde,
                   .sequence = (uint16_t)seq,
                   .flags = (uint8_t)flags,
                   .group = 2,
                   .samples = (uint16_t)n,
                   .payload_bytes = n * 2};
  for (unsigned i = 0; i < n; i++) {
    p.payload[i * 2] = (uint8_t)i;
    p.payload[i * 2 + 1] = 0x12;
  }
  return p;
}
int main(void) {
  uint8_t wire[IC_MAX_PACKET];
  ic_packet_t p = audio(0x1234, IC_START, 100), decoded;
  size_t n = ic_encode(wire, sizeof(wire), false, &p);
  assert(n == 209 && wire[0] == 1 && wire[2] == 0x34 && wire[3] == 0x12 &&
         wire[4] == 0x0a && wire[5] == 0xbc && wire[6] == 0xde &&
         wire[8] == 100);
  assert(ic_decode(&decoded, false, wire, n) && decoded.sender == p.sender &&
         decoded.samples == 100);
  p = audio(65535, 0, 320);
  n = ic_encode(wire, sizeof(wire), true, &p);
  assert(n == 653 && wire[0] == 'I' && wire[1] == 'C' && wire[2] == 4 &&
         wire[11] == 0x40 && wire[12] == 1);
  assert(ic_decode(&decoded, true, wire, n));
  for (size_t i = 0; i < 13; i++)
    assert(!ic_decode(&decoded, true, wire, i));
  assert(!ic_decode(&decoded, true, wire, n - 1));
  wire[2] = 3;
  assert(!ic_decode(&decoded, true, wire, n));
  wire[2] = 4;
  wire[11] = 255;
  wire[12] = 255;
  assert(!ic_decode(&decoded, true, wire, n));
  p = audio(1, IC_ENCRYPTED, 100);
  p.payload_bytes = 208;
  memset(p.payload + 200, 0, 8);
  n = ic_encode(wire, sizeof(wire), false, &p);
  assert(n == 217 && ic_decode(&decoded, false, wire, n));
  assert(!ic_accept(&p, p.sender, IC_DIRECT, 1, true));
  assert(ic_accept(&p, 1, IC_DIRECT, 1, true));
  assert(!ic_accept(&p, 1, IC_LAN, 1, true));
  assert(ic_accept(&p, 1, IC_LAN, 2, true));
  assert(ic_accept(&p, 1, IC_LAN, 0, true));
  assert(ic_accept(&p, 1, IC_WAN, 1, true));
  assert(!ic_accept(&p, 1, IC_DIRECT, 1, false));
  assert(ic_valid_pin("") && ic_valid_pin("12345678") &&
         ic_valid_pin("0123456789"));
  assert(!ic_valid_pin("1234567") && !ic_valid_pin("1234abcd") &&
         !ic_valid_pin("12345678901"));
  assert(ic_valid_room("Abc123") && ic_valid_room("abcdefghijk"));
  assert(!ic_valid_room("12345") && !ic_valid_room("123 456"));
  char history[6][12] = {{0}};
  ic_room_history_add(history, "111111");
  ic_room_history_add(history, "222222");
  ic_room_history_add(history, "111111");
  assert(!strcmp(history[0], "111111") && !strcmp(history[1], "222222") &&
         !history[2][0]);
  ic_receiver_t r = {0};
  int16_t out[320];
  p = audio(65535, IC_START, 100);
  ic_receiver_push(&r, &p, 1000);
  assert(r.receiving && r.count == 100);
  assert(!ic_receiver_play(&r, out, 100, 1001));
  p = audio(0, 0, 100);
  ic_receiver_push(&r, &p, 1006);
  assert(r.count == 200 && !r.lost);
  ic_receiver_push(&r, &p, 1006);
  assert(r.count == 200); /* duplicate */
  p = audio(2, IC_END, 0);
  ic_receiver_push(&r, &p, 1012);
  assert(r.lost == 1);
  assert(ic_receiver_play(&r, out, 320, 1013) == 200 && out[0] == 0x1200 &&
         !r.receiving);
  memset(&r, 0, sizeof(r));
  p = audio(1, IC_START, 100);
  ic_receiver_push(&r, &p, 1500);
  r.playing = true;
  assert(ic_receiver_play(&r, out, 320, 1501) == 100 &&
         r.underrun_samples == 220);
  ic_receiver_reset_audio(&r);
  p = audio(3, IC_START, 100);
  ic_receiver_push(&r, &p, 2000);
  assert(ic_receiver_play(&r, out, 320, 2600) == 100 &&
         !r.receiving); /* lost END */
  p = audio(4, IC_START, 100);
  ic_receiver_push(&r, &p, 3000);
  p.sender = 0x12345;
  p.flags = 0;
  ic_receiver_push(&r, &p, 3001);
  assert(r.count == 100 && r.speaker == 0xabcde); /* simultaneous peer */
  ic_receiver_reset_audio(&r);
  p = audio(5, IC_START, 400);
  ic_receiver_push(&r, &p, 4000);
  for (unsigned i = 6; i < 35; i++) {
    p.sequence = (uint16_t)i;
    p.flags = 0;
    ic_receiver_push(&r, &p, 4000 + i);
  }
  assert(r.count == IC_RING_SAMPLES && r.overflow > 0);
  assert(ic_receiver_play(&r, out, 320, 4050) == 320);
  assert(ic_online(&r, 4050) == 3 && ic_online(&r, 11000) == 1);
  /* Monotonic 32-bit wrap must not expire a live peer. */
  memset(&r, 0, sizeof(r));
  p = audio(1, IC_START, 100);
  ic_receiver_push(&r, &p, UINT32_MAX - 10);
  assert(ic_online(&r, 10) == 2 && !ic_receiver_play(&r, out, 100, 10));
  memset(&r, 0, sizeof(r));
  p = audio(1000, IC_START, 100);
  ic_receiver_push(&r, &p, 1000);
  ic_receiver_reset_audio(&r);
  p.sequence = 0;
  ic_receiver_push(&r, &p, 2000);
  assert(!r.receiving &&
         r.peers[0].last_ms == 1000); /* rejected replay does not extend life */
  ic_receiver_push(&r, &p, 7000);
  assert(r.receiving && r.count == 100 && r.peers[0].sequence == 0);
  ic_receiver_reset_audio(&r);
  p.sequence = 1;
  ic_receiver_push(&r, &p, 7001);
  assert(r.receiving);
  int32_t dc = 0;
  bool gate = false;
  uint32_t hang = 0;
  memset(out, 0, sizeof(out));
  ic_process_mic(out, 320, &dc, &gate, &hang, 1000);
  assert(!gate && out[0] == 0);
  for (unsigned i = 0; i < 320; i++)
    out[i] = (i % 2) ? 1000 : -1000;
  ic_process_mic(out, 320, &dc, &gate, &hang, 1100);
  assert(gate);
  for (unsigned i = 0; i < 320; i++)
    out[i] = (i % 2) ? 60 : -60;
  gate = false;
  dc = 0;
  hang = 0;
  ic_process_mic_tuned(out, 320, &dc, &gate, &hang, 2000, 0, 2);
  assert(!gate && out[0] == 0); /* strong gate suppresses quiet noise */
  for (unsigned i = 0; i < 320; i++)
    out[i] = (i % 2) ? 20000 : -20000;
  ic_process_mic_tuned(out, 320, &dc, &gate, &hang, 2100, 2, 2);
  assert(gate && out[1] == 32767 && out[2] == -32768); /* saturating gain */
  puts("Intercom protocol, filtering, buffering, expiry and configuration "
       "logic: PASS");
  return 0;
}
