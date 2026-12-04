#include "bsp_button.h"
#include "intercom_app.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * Tech-style design tokens.
 *
 * The panel is a 240x320 RGB565 raster driven from a 128x160 logical canvas
 * (nx = 15/8, ny = 2), so one logical pixel of stroke lands as a 2 px hairline
 * and two logical pixels as a 4 px structural line. Colours are RGB565; the
 * comment carries the sRGB source so the palette can be reviewed without
 * unpacking bit fields.
 * ------------------------------------------------------------------------ */
#define C_BG 0x0021    /* #000808 space black, OLED friendly                */
#define C_GRID 0x00C4  /* #001821 engineering grid, tuned under text      */
#define C_HAIR 0x11E9  /* #103C49 structural hairline                        */
#define C_CYAN 0x073F  /* #00E6FF electric cyan, primary accent              */
#define C_IDLE 0x4D38  /* #4AA6C5 secondary cyan, quiet labels               */
#define C_TX 0xFCE4    /* #FF9E21 transmit amber                             */
#define C_RX 0xFA69    /* #FF4C49 receive red                                */
#define C_WARN 0xFD84  /* #FFB221 warning yellow                             */
#define C_ERR 0xFA69   /* #FF4C49 alert red                                  */
#define C_DIM 0x9D36   /* #9CA6B4 muted text                                 */
#define C_PANEL 0x1082 /* dark panel behind the PTT bar                      */
#define C_SEL 0x09C8   /* #083847 selected-row wash                          */
#define C_WHITE 0xFFFF
/* Central status field: a hairline outline with heavier colour-coded corner
 * brackets, so the state colour never has to fight the body text. */
#define HUD_X 3
#define HUD_Y 35
#define HUD_W 122
#define HUD_H 64
/* PTT bar. The volume row and this bar keep their original bands so the
 * partial-redraw optimisation in ic_ui_refresh() stays exact. */
#define BAR_Y 144
#define VOL_Y 117

extern const lv_font_t intercom_native_20, intercom_native_30,
    intercom_native_32;
static lv_obj_t *image;
static lv_layer_t *draw_layer;
static void paint_contents(void);
static int nx(int x) { return x * 15 / 8; }
static int ny(int y) { return y * 2; }
static lv_color_t color565(uint16_t v) {
  return lv_color_make((uint8_t)(((v >> 11) & 31) * 255 / 31),
                       (uint8_t)(((v >> 5) & 63) * 255 / 63),
                       (uint8_t)((v & 31) * 255 / 31));
}

/* --------------------------------------------------------------------------
 * Primitives. Every box is an outline plus, where needed, a solid fill, which
 * keeps the "1 px frame / 2 px accent" language consistent across pages.
 * ----------------------------------------------------------------------- */
static void fill(int x, int y, int w, int h, uint16_t c) {
  if (w <= 0 || h <= 0)
    return;
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = color565(c);
  lv_area_t area = {nx(x), ny(y), nx(x + w) - 1, ny(y + h) - 1};
  lv_draw_rect(draw_layer, &d, &area);
}
static void dot(int x, int y, uint16_t c) { fill(x, y, 1, 1, c); }
static void hline(int x, int y, int w, uint16_t c) { fill(x, y, w, 1, c); }
static void vline(int x, int y, int h, uint16_t c) { fill(x, y, 1, h, c); }
static void line(int x, int y, int xx, int yy, uint16_t c) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = color565(c);
  d.width = 2;
  d.p1.x = nx(x);
  d.p1.y = ny(y);
  d.p2.x = nx(xx);
  d.p2.y = ny(yy);
  lv_draw_line(draw_layer, &d);
}
static void rect(int x, int y, int w, int h, uint16_t c) {
  if (w <= 1 || h <= 1) {
    fill(x, y, w, h, c);
    return;
  }
  hline(x, y, w, c);
  hline(x, y + h - 1, w, c);
  vline(x, y, h, c);
  vline(x + w - 1, y, h, c);
}
/* Outline with 45 degree cut corners; the shape used for committed controls. */
static void chamfer(int x, int y, int w, int h, int cut, uint16_t c) {
  int x1 = x + w - 1, y1 = y + h - 1;
  if (cut > w / 2)
    cut = w / 2;
  if (cut > h / 2)
    cut = h / 2;
  if (cut < 1) {
    rect(x, y, w, h, c);
    return;
  }
  hline(x + cut, y, w - 2 * cut, c);
  hline(x + cut, y1, w - 2 * cut, c);
  vline(x, y + cut, h - 2 * cut, c);
  vline(x1, y + cut, h - 2 * cut, c);
  for (int i = 0; i < cut; i++) {
    dot(x + cut - i - 1, y + i + 1, c);
    dot(x1 - cut + i + 1, y + i + 1, c);
    dot(x + cut - i - 1, y1 - i - 1, c);
    dot(x1 - cut + i + 1, y1 - i - 1, c);
  }
}
/* L shaped corner brackets; t is the arm thickness in logical pixels. */
static void brackets(int x, int y, int w, int h, int arm, int t, uint16_t c) {
  int x1 = x + w - 1, y1 = y + h - 1;
  if (arm < t)
    arm = t;
  for (int i = 0; i < t; i++) {
    hline(x, y + i, arm, c);
    vline(x + i, y, arm, c);
    hline(x1 - arm + 1, y + i, arm, c);
    vline(x1 - i, y, arm, c);
    hline(x, y1 - i, arm, c);
    vline(x + i, y1 - arm + 1, arm, c);
    hline(x1 - arm + 1, y1 - i, arm, c);
    vline(x1 - i, y1 - arm + 1, arm, c);
  }
}
/* Segmented level meter; the top two segments warn before the scale clips. */
static void meter(int x, int y, int w, int h, unsigned lit, unsigned seg) {
  for (unsigned i = 0; i < seg; i++) {
    int bx = x + (int)i * (w / (int)seg);
    fill(bx, y, w / (int)seg - 1, h,
         i < lit ? (i >= seg - 2 ? C_WARN : C_CYAN) : C_HAIR);
  }
}
static void battery_glyph(int x, int y, int pct, uint16_t c) {
  rect(x, y, 10, 8, c);
  fill(x + 10, y + 2, 2, 4, c);
  int inner = pct < 0 ? 0 : pct > 100 ? 100 : pct;
  inner = inner * 6 / 100;
  if (inner > 0)
    fill(x + 2, y + 2, inner, 4, c);
}
/* 30x30 raster pitch keeps the field square after the non-uniform upscale. */
static void bg_grid(void) {
  for (int x = 16; x < 128; x += 16)
    vline(x, 0, 160, C_GRID);
  for (int y = 15; y < 160; y += 15)
    hline(0, y, 128, C_GRID);
}
static void draw_frame(lv_event_t *event) {
  draw_layer = lv_event_get_layer(event);
  lv_draw_rect_dsc_t bg;
  lv_draw_rect_dsc_init(&bg);
  bg.bg_color = color565(C_BG);
  lv_area_t screen = {0, 0, 239, 319};
  lv_draw_rect(draw_layer, &bg, &screen);
  bg_grid();
  rect(0, 0, 128, 160, C_HAIR);
  paint_contents();
  draw_layer = NULL;
}

static ic_status_t last;
/* All UI entry points hold the LVGL mutex; share edit scratch across actions.
 */
static ic_config_t edit_config;
enum { HOME, MENU, GROUP, WAN, ROOM, HISTORY, AUDIO };
static unsigned page, selected, group_selected, wan_selected, history_selected,
    digit, audio_selected;
static char room_edit[12] = "000000";
static const char *modes[] = {"", "局域", "广域"};
static const char *toast;
static uint32_t toast_until;
static bool toast_was_visible;
static uint32_t test_result_until;
static bool test_result_visible;
static void paint(void);
static bool toast_visible(void) {
  return toast && (int32_t)(lv_tick_get() - toast_until) < 0;
}

/* --------------------------------------------------------------------------
 * Text: one glyph per draw call, so the decoder still owns the advance widths
 * (6*size for ASCII, 17 for CJK) that every page layout below is built on.
 * ----------------------------------------------------------------------- */
static unsigned decode(const char **p) {
  const unsigned char *s = (const unsigned char *)*p;
  if (*s < 128) {
    (*p)++;
    return *s;
  }
  if ((*s & 0xf0) == 0xe0 && s[1] && s[2] && (s[1] & 0xc0) == 0x80 &&
      (s[2] & 0xc0) == 0x80) {
    *p += 3;
    return ((*s & 15) << 12) | ((s[1] & 63) << 6) | (s[2] & 63);
  }
  /* Unsupported/invalid network text gets an explicit box, never partial UTF-8.
   */
  unsigned n = (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf8) == 0xf0 ? 4 : 1;
  while (n-- && **p)
    (*p)++;
  return 0xfffd;
}
static int width(const char *s, int size) {
  int w = 0;
  while (*s)
    w += decode(&s) < 128 ? 6 * size : 17;
  return w;
}
static void bitmap(int x, int y, const uint8_t *b, uint16_t c) {
  for (int yy = 0; yy < 16; yy++)
    for (int xx = 0; xx < 16; xx++)
      if (b[yy * 2 + xx / 8] & (0x80 >> (xx % 8)))
        dot(x + xx, y + yy, c);
}
static void text(int x, int y, const char *s, uint16_t c, int size) {
  while (*s) {
    const char *begin = s;
    unsigned code = decode(&s);
    char ch[5] = {0};
    if (code == 0xfffd) {
      rect(x, y, 16, 16, c);
      x += 17;
      continue;
    }
    memcpy(ch, begin, (size_t)(s - begin));
    const lv_font_t *font =
        code < 128 ? (size == 1 ? &intercom_native_20 : &intercom_native_32)
                   : &intercom_native_30;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = font;
    d.color = color565(c);
    d.text = ch;
    d.text_local = 1;
    int top = ny(y) + (32 - (int)font->line_height) / 2;
    lv_area_t area = {nx(x), top, nx(x) + 35, top + (int)font->line_height - 1};
    lv_draw_label(draw_layer, &d, &area);
    x += code < 128 ? 6 * size : 17;
  }
}
static void centered(int y, const char *s, uint16_t c, int size) {
  text(64 - width(s, size) / 2, y, s, c, size);
}
static unsigned history_count(void) {
  unsigned n = 0;
  while (n < 6 && last.history[n][0])
    n++;
  return n;
}

/* --------------------------------------------------------------------------
 * State layers. Link state describes whether the transport can carry audio at
 * all, and it outranks call state; call state outranks power and focus. A
 * disconnected radio therefore never shows an audio waveform.
 * ----------------------------------------------------------------------- */
enum { LK_OK, LK_HUNT, LK_LOST };
typedef struct {
  uint16_t color;
  const char *word;
  const char *code;
  int size;
  int stage; /* 0 static baseline, 1 waveform, 2 nickname bitmap row */
} hud_t;
static int link_state(void) {
  if (!last.radio_ok)
    return LK_LOST;
  if (last.mode == IC_DIRECT)
    return LK_OK;
  if (last.ap_enabled)
    return LK_HUNT;
  if (!last.wifi_connected)
    return LK_LOST;
  if (last.mode == IC_WAN) {
    if (!last.room[0])
      return LK_HUNT;
    if (last.room_result > 2)
      return LK_HUNT;
  }
  return LK_OK;
}
static hud_t hud_state(void) {
  static char rx[16];
  hud_t h = {C_IDLE, "空闲", "STANDBY", 2, 0};
  if (last.updating)
    h = (hud_t){C_WARN, "OTA UPDATE", "PLEASE WAIT", 1, 0};
  else if (!last.button_ok)
    h = (hud_t){C_ERR, "KEY ERROR", "SELF TEST", 1, 0};
  else if (!last.audio_ok)
    h = (hud_t){C_ERR, "AUDIO ERROR", "AUDIO", 1, 0};
  else if (!last.radio_ok)
    h = (hud_t){C_ERR, "RADIO ERROR", "RADIO", 1, 0};
  else if (last.page_answered)
    h = (hud_t){C_WARN, "对方已应答", "ANSWERED", 2, 0};
  else if (link_state() == LK_LOST)
    h = (hud_t){C_ERR, "连接断开", "LINK DOWN", 2, 0};
  else if (link_state() == LK_HUNT)
    h = (hud_t){C_WARN, "连接中", "LINKING", 2, 0};
  else if (last.paging)
    h = (hud_t){C_WARN, "寻呼中", "PAGE", 2, 0};
  else if (last.transmitting)
    h = (hud_t){C_TX, "讲话中", "TX", 2, 1};
  else if (last.receiving) {
    snprintf(rx, sizeof(rx), "听:%05lX", (unsigned long)(last.speaker & 0xfffff));
    h = last.speaker_nick_valid ? (hud_t){C_RX, "", "RX", 2, 2}
                                : (hud_t){C_RX, rx, "RX", 2, 1};
  } else if (last.battery >= 0 && last.battery <= 15)
    h = (hud_t){C_WARN, "电量低", "LOW BAT", 2, 0};
  else if (last.online <= 1 && (last.mode != IC_WAN || last.room_members <= 1))
    h = (hud_t){C_DIM, "NO PEER", "IDLE", 2, 0};
  return h;
}
static void wave(uint16_t c) {
  static const uint8_t wf[48] = {3, 4, 6, 9, 7,  5, 3, 4, 8, 10, 12, 9,
                                 6, 4, 3, 5, 7,  6, 4, 5, 8, 11, 9,  6,
                                 4, 3, 5, 7, 9,  8, 5, 4, 3, 6,  8,  7,
                                 5, 4, 6, 9, 10, 8, 6, 4, 3, 5,  7,  4};
  int px = 12, py = 87 - (wf[0] - 7);
  for (int i = 1; i < 48; i++) {
    int x = 12 + 103 * i / 47, y = 87 - (wf[i] - 7);
    line(px, py, x, y, c);
    px = x;
    py = y;
  }
}
static void flatline(uint16_t c) {
  for (int x = 12; x < 116; x += 8)
    hline(x, 87, 4, c);
}

/* --------------------------------------------------------------------------
 * Shared chrome.
 * ----------------------------------------------------------------------- */
static void title(const char *s) {
  fill(0, 3, 2, 13, C_CYAN);
  text(7, 3, s, C_CYAN, 2);
  hline(0, 19, 26, C_CYAN);
  hline(26, 19, 102, C_HAIR);
}
/* One selected row: wash plus a 2 px cyan rail, the same shape on every page. */
static void row_mark(int y, bool on) {
  if (!on)
    return;
  fill(2, y - 2, 118, 16, C_SEL);
  fill(2, y - 2, 2, 16, C_CYAN);
}
/* Position rail: one pip per entry, the current one taller and lit. */
static void posrail(unsigned n, unsigned at, int y0, int dy) {
  for (unsigned i = 0; i < n; i++)
    fill(123, y0 + (int)i * dy, 2, i == at ? 8 : 3, i == at ? C_CYAN : C_HAIR);
}

static void home(void) {
  char b[96];
  int lk = link_state();
  uint16_t rail_c = lk == LK_LOST ? C_ERR : lk == LK_HUNT ? C_WARN : C_CYAN;
  /* Row 1: link rail, identity, mode, battery. */
  fill(0, 3, 2, 15, rail_c);
  text(4, 4, "ID", C_DIM, 1);
  snprintf(b, sizeof(b), "%05lX", (unsigned long)(last.self & 0xfffff));
  text(18, 4, b, C_CYAN, 1);
  const char *mode = modes[last.mode <= IC_WAN ? last.mode : 0];
  text(85 - width(mode, 1), 4, mode, C_IDLE, 1);
  uint16_t bc = C_HAIR;
  if (last.battery >= 0 && last.battery <= 100) {
    bc = last.battery <= 15   ? C_ERR
         : last.battery <= 30 ? C_WARN
                              : C_IDLE;
    snprintf(b, sizeof(b), "%d%%", last.battery);
  } else {
    strcpy(b, "--%");
  }
  int battery_text_x = 127 - width(b, 1);
  battery_glyph(battery_text_x - 14, 8, last.battery, bc);
  text(battery_text_x, 4, b,
       last.battery >= 0 && last.battery <= 15 ? C_ERR : C_IDLE, 1);
  /* Row 2: transport status, coloured by the same link layer. */
  if (last.mode == IC_WAN) {
    if (!last.wifi_connected)
      strcpy(b, "WiFi断开");
    else if (!last.room[0])
      strcpy(b, "未选房间");
    else if (last.room_result > 2)
      strcpy(b, "中继待连");
    else
      snprintf(b, sizeof(b), "房内%u台 已连", last.room_members);
  } else if (last.mode == IC_LAN) {
    if (!last.wifi_connected)
      strcpy(b, "WiFi断开");
    else if (last.group)
      snprintf(b, sizeof(b), "组%c 在线%u%s", 'A' + last.group - 1, last.online,
               last.wifi_connected ? " U" : "");
    else
      snprintf(b, sizeof(b), "通配 在线%u%s", last.online,
               last.wifi_connected ? " U" : "");
  } else
    snprintf(b, sizeof(b), "信道%u 在线%u%s", last.channel, last.online,
             last.wifi_connected ? " U" : "");
  text(4, 20, b, lk == LK_LOST ? C_ERR : lk == LK_HUNT ? C_WARN : C_IDLE, 1);

  /* Central status field. */
  hud_t h = hud_state();
  rect(HUD_X, HUD_Y, HUD_W, HUD_H, C_HAIR);
  brackets(HUD_X, HUD_Y, HUD_W, HUD_H, 10, 2, h.color);
  if (h.stage == 2) {
    for (unsigned i = 0; i < 6; i++)
      bitmap(16 + (int)i * 16, HUD_Y + 7, last.speaker_nick + i * 32, C_WHITE);
  } else
    centered(42, h.word, h.color, h.size);
  centered(61, h.code, C_DIM, 1);
  if (h.stage)
    wave(h.color);
  else
    flatline(C_HAIR);

  /* Network address line. */
  if (last.wifi_connected && last.ip[0])
    snprintf(b, sizeof(b), "IP:%s", last.ip);
  else if (last.wifi_connected)
    strcpy(b, "WiFi CONNECTED");
  else if (last.ap_enabled)
    strcpy(b, "AP: 192.168.4.1");
  else
    strcpy(b, "WiFi WAIT");
  text(4, 101, b, last.wifi_connected && last.ip[0] ? C_IDLE : C_DIM, 1);

  /* Volume row: label, readout, ten-segment scale. Only this band changes when
   * the volume does, which is what ic_ui_refresh() invalidates. */
  text(4, VOL_Y, "音量", C_DIM, 1);
  snprintf(b, sizeof(b), "%u%%", last.volume);
  text(40, VOL_Y, b, C_CYAN, 1);
  unsigned lit = last.volume * 10 / 100;
  if (lit > 10)
    lit = 10;
  meter(68, 120, 60, 9, lit, 10);

  /* PTT bar. The chamfer and the beam under it are the press feedback. */
  fill(0, BAR_Y, 128, 16, C_PANEL);
  hline(0, BAR_Y, 128, C_HAIR);
  uint16_t beam = last.transmitting ? C_TX : last.receiving ? C_RX : C_IDLE;
  if (last.transmitting || last.receiving)
    fill(0, BAR_Y + 15, 128, 1, beam);
  chamfer(1, BAR_Y + 1, 126, 14, 4,
          last.key_locked ? C_ERR : last.transmitting ? C_TX
                                      : last.receiving ? C_RX
                                                       : C_HAIR);
  if (toast_visible())
    centered(BAR_Y + 1, toast, C_WARN, 1);
  else if (last.key_locked)
    centered(BAR_Y + 1, "锁键 长按-解锁", C_WARN, 1);
  else if (last.battery >= 0 && last.battery <= 15) {
    snprintf(b, sizeof(b), "电量%d%%请充电", last.battery);
    centered(BAR_Y + 1, b, C_WARN, 1);
  } else if (last.paging)
    centered(BAR_Y + 1, "双击取消", C_WARN, 1);
  else
    centered(BAR_Y + 1, "长按对讲 双击寻呼", last.transmitting ? C_TX : C_WHITE, 1);
}
static void button_test(void) {
  title("按键自检");
  if (!last.button_test_active) {
    bool done = last.button_test_mask == 7;
    uint16_t c = done ? C_CYAN : C_ERR;
    for (unsigned i = 0; i < 10; i++)
      fill(10 + (int)i * 11, 48, 8, 8, done ? C_CYAN : C_HAIR);
    centered(32, done ? "自检完成" : "TIMEOUT", c, 2);
    centered(66, done ? "SELF TEST OK" : "SELF TEST FAIL", C_DIM, 1);
    text(4, 105, "+ UP  - DOWN  PTT OK", C_DIM, 1);
    return;
  }
  unsigned step = 0;
  while (step < 3 && (last.button_test_mask & (1u << step)))
    step++;
  if (step > 2)
    step = 2;
  const char *labels[] = {"请按音量+键", "请按音量-键", "请按对讲键"};
  char b[12];
  snprintf(b, sizeof(b), "%u/3", step + 1);
  centered(30, b, C_CYAN, 2);
  for (unsigned i = 0; i < 3; i++)
    fill(46 + (int)i * 14, 56, 10, 4, i <= step ? C_CYAN : C_HAIR);
  centered(68, labels[step], C_CYAN, 2);
  text(4, 105, "等待按键", C_DIM, 1);
  text(4, 122, "30s ADC", C_DIM, 1);
  text(4, 139, "按顺序按键", C_DIM, 1);
}
static void paint_contents(void) {
  char b[64];
  if (last.button_test_active || test_result_visible)
    button_test();
  else if (page == HOME)
    home();
  else if (page == MENU) {
    title("设置");
    const char *items[] = {"局域网", "广域网", "音频设置"};
    for (unsigned row = 0; row < 3; row++) {
      unsigned item = row;
      int y = 25 + (int)row * 17;
      row_mark(y, item == selected);
      text(14, y, items[item], item == selected ? C_CYAN : C_DIM, 2);
    }
    posrail(3, selected, 34, 18);
    if (last.wifi_connected) {
      snprintf(b, sizeof(b), "IP:%s", last.ip);
      text(4, 105, b, C_DIM, 1);
    } else if (last.ap_enabled) {
      text(4, 105, "连接:192.168.4.1", C_DIM, 1);
    } else {
      text(4, 105, "WiFi中 30s热点", C_WARN, 1);
    }
    snprintf(b, sizeof(b), "房间号:%s", last.room[0] ? last.room : "--");
    text(4, 122, b, C_CYAN, 1);
  } else if (page == GROUP) {
    title("区域组");
    if (!group_selected)
      strcpy(b, "通配(都收)");
    else
      snprintf(b, sizeof(b), "%c组(%u)", 'A' + group_selected - 1,
               group_selected);
    int w = width(b, 2) + 24;
    chamfer(64 - w / 2, 30, w, 26, 5, C_CYAN);
    centered(35, b, C_CYAN, 2);
    line(6, 130, 10, 126, C_CYAN);
    line(14, 130, 10, 126, C_CYAN);
    line(6, 136, 10, 140, C_CYAN);
    line(14, 136, 10, 140, C_CYAN);
    text(18, 100, "加减选组", C_DIM, 1);
    chamfer(4, 116, width("PTT存盘", 1) + 14, 22, 5, C_TX);
    text(11, 119, "PTT存盘", C_TX, 1);
    text(4, 143, "combo回主菜单", C_DIM, 1);
  } else if (page == WAN) {
    title("广域网");
    const char *items[] = {"建房(随机)", "输入房间号", "历史房间"};
    unsigned n = history_count() ? 3 : 2;
    if (wan_selected >= n)
      wan_selected = 0;
    for (unsigned i = 0; i < n; i++) {
      int y = 29 + (int)i * 17;
      row_mark(y, i == wan_selected);
      text(14, y, items[i], i == wan_selected ? C_CYAN : C_DIM, 2);
    }
    posrail(n, wan_selected, 31, 17);
    text(4, 105, "+/-选择", C_DIM, 1);
    text(4, 122, "PTT确定", C_WHITE, 1);
    text(4, 139, "combo回主菜单", C_DIM, 1);
  } else if (page == ROOM) {
    title("房间号");
    for (unsigned i = 0; i < 6; i++) {
      char ch[2] = {room_edit[i], 0};
      int x = 23 + (int)i * 14;
      if (i == digit) {
        fill(x - 3, 24, 14, 22, C_SEL);
        chamfer(x - 3, 24, 14, 22, 3, C_CYAN);
      }
      text(x, 28, ch, i == digit ? C_CYAN : C_WHITE, 2);
    }
    text(4, 105, "combo减位/跳过", C_DIM, 1);
    text(4, 122, "加减选位", C_DIM, 1);
    text(4, 139, "PTT建房/加入", C_WHITE, 1);
  } else if (page == AUDIO) {
    title("音频设置");
    const char *gain[] = {"1.0x", "1.5x", "2.0x"};
    const char *noise[] = {"关闭", "标准", "强"};
    snprintf(b, sizeof(b), "麦克风:%s",
             gain[last.mic_gain <= 2 ? last.mic_gain : 0]);
    row_mark(30, !audio_selected);
    text(14, 30, b, audio_selected ? C_DIM : C_CYAN, 1);
    snprintf(b, sizeof(b), "降噪:%s",
             noise[last.noise_mode <= 2 ? last.noise_mode : 1]);
    row_mark(52, audio_selected);
    text(14, 52, b, audio_selected ? C_CYAN : C_DIM, 1);
    text(4, 105, "+/-选择 PTT换档", C_DIM, 1);
    text(4, 139, "长按-返回", C_DIM, 1);
  } else {
    title("历史房间");
    unsigned n = history_count();
    if (!n)
      text(14, 30, "暂无历史", C_DIM, 2);
    for (unsigned i = 0; i < n; i++) {
      int y = 26 + (int)i * 17;
      row_mark(y, i == history_selected);
      text(14, y, last.history[i], i == history_selected ? C_CYAN : C_DIM,
           width(last.history[i], 2) > 104 ? 1 : 2);
    }
    text(4, 139, "加减选 PTT加入", C_DIM, 1);
  }
}
static void paint(void) {
  if (image)
    lv_obj_invalidate(image);
}
bool ic_ui_settings(void) { return page != HOME; }
static bool send(ic_command_type_t type, unsigned value, const char *room) {
  ic_command_t c = {.type = type, .value = value};
  if (room)
    snprintf(c.room, sizeof(c.room), "%s", room);
  bool ok = ic_app_command(&c);
  toast = ok ? "SAVING..." : "BUSY";
  toast_until = lv_tick_get() + 1500;
  return ok;
}
static bool join_room(unsigned op, const char *room) {
  ic_config_t *config = &edit_config;
  uint32_t revision;
  if (!ic_app_config_snapshot(config, &revision))
    return false;
  if (config->mode == IC_WAN)
    return send(IC_CMD_ROOM, op, room);
  if (!ic_config_room_action(config, room, op))
    return false;
  config->mode = IC_WAN;
  bool ok = ic_app_set_config(config, revision, NULL);
  toast = ok ? "SAVING..." : "BUSY";
  toast_until = lv_tick_get() + 1500;
  return ok;
}
bool ic_ui_key(unsigned btn, unsigned ev) {
  if (page == HOME) {
    if (last.key_locked)
      return false;
    if (btn == BSP_BTN_UP && ev == BSP_BTN_LONG) {
      page = MENU;
      selected = 0;
      toast = NULL;
      paint();
    } else if (btn == BSP_BTN_OK && ev == BSP_BTN_DOUBLE) {
      (void)send(IC_CMD_PAGE, 0, NULL);
      toast = NULL;
      paint();
    }
    return page != HOME;
  }
  /* The C3 ADC ladder cannot report both volume keys simultaneously.
   * Long DOWN replaces the original combo key; OK is original PTT. */
  if (btn == BSP_BTN_DOWN && ev == BSP_BTN_LONG) {
    if (page == ROOM && digit)
      digit--;
    else
      page = page == MENU ? HOME : MENU;
    toast = NULL;
    paint();
    return page != HOME;
  }
  if (ev != BSP_BTN_CLICK)
    return true;
  bool up = btn == BSP_BTN_UP, down = btn == BSP_BTN_DOWN,
       ok = btn == BSP_BTN_OK;
  if (page == MENU) {
    if (up)
      selected = (selected + 2) % 3;
    if (down)
      selected = (selected + 1) % 3;
    if (ok) {
      if (selected == 0) {
        group_selected = last.group;
        page = GROUP;
      } else if (selected == 1) {
        wan_selected = 0;
        page = WAN;
      } else if (selected == 2) {
        audio_selected = 0;
        page = AUDIO;
      }
    }
  } else if (page == GROUP) {
    if (up)
      group_selected = (group_selected + 7) % 8;
    if (down)
      group_selected = (group_selected + 1) % 8;
    if (ok) {
      ic_config_t *config = &edit_config;
      uint32_t revision;
      if (ic_app_config_snapshot(config, &revision)) {
        config->mode = IC_LAN;
        config->group = (uint8_t)group_selected;
        if (ic_app_set_config(config, revision, NULL)) {
          toast = "SAVING...";
          toast_until = lv_tick_get() + 1500;
          page = MENU;
        } else
          toast = "BUSY";
      }
    }
  } else if (page == WAN) {
    unsigned n = history_count() ? 3 : 2;
    if (up)
      wan_selected = (wan_selected + n - 1) % n;
    if (down)
      wan_selected = (wan_selected + 1) % n;
    if (ok) {
      if (wan_selected == 0) {
        char room[12];
        snprintf(room, sizeof(room), "%06u", ic_app_random_room());
        if (join_room(2, room))
          page = HOME;
      } else if (wan_selected == 1) {
        strcpy(room_edit, "000000");
        digit = 0;
        page = ROOM;
      } else {
        history_selected = 0;
        page = HISTORY;
      }
    }
  } else if (page == ROOM) {
    if (up)
      room_edit[digit] = '0' + (room_edit[digit] - '0' + 1) % 10;
    if (down)
      digit = (digit + 1) % 6;
    if (ok && join_room(1, room_edit))
      page = HOME;
  } else if (page == AUDIO) {
    if (up || down)
      audio_selected = 1 - audio_selected;
    if (ok)
      send(audio_selected ? IC_CMD_NOISE_MODE : IC_CMD_MIC_GAIN,
           ((audio_selected ? last.noise_mode : last.mic_gain) + 1) % 3, NULL);
  } else {
    unsigned n = history_count();
    if (n) {
      if (up)
        history_selected = (history_selected + n - 1) % n;
      if (down)
        history_selected = (history_selected + 1) % n;
      if (ok && join_room(1, last.history[history_selected]))
        page = HOME;
    }
  }
  paint();
  return page != HOME;
}
void ic_ui_init(void) {
  lv_obj_t *screen = lv_obj_create(NULL);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(screen, color565(C_BG), 0);
  image = lv_obj_create(screen);
  lv_obj_remove_style_all(image);
  lv_obj_remove_flag(image, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(image, 240, 320);
  lv_obj_add_event_cb(image, draw_frame, LV_EVENT_DRAW_MAIN, NULL);
  lv_obj_set_pos(image, 0, 0);
  lv_screen_load(screen);
  paint();
}
void ic_ui_refresh(const ic_status_t *s) {
  ic_status_t visual = *s;
  /* Heap and raw audio-level telemetry do not appear in this UI. */
  visual.free_heap = last.free_heap;
  visual.largest_heap = last.largest_heap;
  if (!s->receiving || s->mode != IC_DIRECT || abs(s->rssi - last.rssi) < 20)
    visual.rssi = last.rssi;
  uint32_t total = s->rx_packets + s->rx_lost,
           old_total = last.rx_packets + last.rx_lost;
  unsigned loss = total ? (unsigned)((uint64_t)s->rx_lost * 100 / total) : 0;
  unsigned old_loss =
      old_total ? (unsigned)((uint64_t)last.rx_lost * 100 / old_total) : 0;
  if (loss == old_loss) {
    visual.rx_packets = last.rx_packets;
    visual.rx_lost = last.rx_lost;
  }
  visual.level = last.level;
  visual.drops = last.drops;
  visual.underrun_samples = last.underrun_samples;
  visual.wifi_reconnects = last.wifi_reconnects;
  visual.last_reconnect_ms = last.last_reconnect_ms;
  visual.audio_test_state = last.audio_test_state;
  memcpy(visual.ap_ssid, last.ap_ssid, sizeof(visual.ap_ssid));

  if (last.button_test_active && !s->button_test_active) {
    test_result_until = lv_tick_get() + 3000;
    test_result_visible = true;
  }
  bool expired =
      test_result_visible && (int32_t)(lv_tick_get() - test_result_until) >= 0;
  if (expired)
    test_result_visible = false;
  /* The save banner is its own timer, so its expiry has to dirty the frame. */
  bool toast_now = toast_visible();
  bool toast_flip = toast_now != toast_was_visible;
  toast_was_visible = toast_now;
  bool changed =
      expired || toast_flip || memcmp(&last, &visual, sizeof(last)) != 0;
  ic_status_t without_volume = visual;
  without_volume.volume = last.volume;
  bool volume_only =
      changed && !expired && !toast_flip && page == HOME &&
      !last.button_test_active && !test_result_visible &&
      memcmp(&last, &without_volume, sizeof(last)) == 0;
  last = visual;
  if (history_selected >= history_count())
    history_selected = 0;
  if (volume_only) {
    lv_area_t area = {0, ny(VOL_Y), 239, ny(140) - 1};
    lv_obj_invalidate_area(image, &area);
  } else if (changed)
    paint();
}
