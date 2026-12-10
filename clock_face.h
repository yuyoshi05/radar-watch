/*
 * clock_face.h  ― 時計画面のデザイン（自由に書き換えてOK）
 *
 * drawClockFace() が約15回/秒呼ばれる。c に描いたものが画面（240x240、中心 120,120）に出る。
 *
 * 数字は hand_digits.h の手書きグリフを使う。
 *   drawHandText(c, "12:34", 中心x, 中心y, 色, 文字間隔)
 *
 * よく使う描画関数（TFT_eSPI）:
 *   c.fillSprite(色) / c.fillCircle(x, y, r, 色) / c.drawLine(x0, y0, x1, y1, 色)
 *   c.fillRect(x, y, w, h, 色) / c.fillTriangle(x0,y0, x1,y1, x2,y2, 色)
 *   c.color565(r, g, b) で色を作る
 */
#pragma once
#include <TFT_eSPI.h>
#if __has_include("hand_digits.h")
#include "hand_digits.h"
#define WATCH_HAS_HAND_DIGITS 1
#else
#define WATCH_HAS_HAND_DIGITS 0
#endif

struct ClockInfo {
  int year, month, day, weekday;   // weekday: 0=日曜
  int hour, minute, second;
  uint32_t ms;
};

// ---------- 手書き数字の描画 ----------
#if WATCH_HAS_HAND_DIGITS
inline int handIndex(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch == ':') return 10;
  return -1;
}

// 1文字描く。左上 (x, y)。戻り値は文字幅
inline int drawHandChar(TFT_eSprite& c, char ch, int x, int y, uint16_t color) {
  int i = handIndex(ch);
  if (i < 0) return 0;
  const HandGlyph& g = HAND_GLYPHS[i];
  for (int yy = 0; yy < g.h; yy++) {
    for (int xx = 0; xx < g.w; xx++) {
      uint8_t a = pgm_read_byte(&g.data[yy * g.w + xx]);
      if (a < 8) continue;
      int px = x + xx, py = y + g.yoff + yy;
      if (a > 247) c.drawPixel(px, py, color);
      else         c.drawPixel(px, py, c.alphaBlend(a, color, c.readPixel(px, py)));
    }
  }
  return g.w;
}

inline int handTextWidth(const char* s, int gap) {
  int w = 0, n = 0;
  for (; *s; s++) { int i = handIndex(*s); if (i >= 0) { w += HAND_GLYPHS[i].w; n++; } }
  return n > 0 ? w + gap * (n - 1) : 0;
}

// 中心 (cx, cy) に文字列を描く。showColon=false でコロンを消す（幅は残す）
inline void drawHandText(TFT_eSprite& c, const char* s, int cx, int cy, uint16_t color,
                         int gap = 3, bool showColon = true) {
  int x = cx - handTextWidth(s, gap) / 2;
  int y = cy - HAND_CELL_H / 2;
  for (; *s; s++) {
    int i = handIndex(*s);
    if (i < 0) continue;
    if (*s == ':' && !showColon) x += HAND_GLYPHS[i].w;
    else                         x += drawHandChar(c, *s, x, y, color);
    x += gap;
  }
}

#endif
// ===== ここから下が時計のデザイン =====

inline void drawClockFace(TFT_eSprite& c, const ClockInfo& t) {
  const uint16_t BG   = TFT_BLACK;
  const uint16_t CYAN = c.color565(0, 230, 255);

  c.fillSprite(BG);

  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
  bool colonOn = (t.ms / 500) % 2 == 0;   // コロンを0.5秒ごとに点滅
#if WATCH_HAS_HAND_DIGITS
  drawHandText(c, buf, 120, 120, CYAN, 4, colonOn);
#else
  if (!colonOn) buf[2] = ' ';
  c.setTextDatum(MC_DATUM);
  c.setTextColor(CYAN, BG);
  c.drawString(buf, 120, 120, 4);
#endif
}

inline void drawIdleFace(TFT_eSprite& c, const ClockInfo& t) {
  (void)t;
  const uint16_t CYAN = c.color565(0, 220, 245);
  // Non-blocking blink, independent of the clock time.
  static uint32_t start = millis();
  static uint32_t interval = 10000;
  uint32_t elapsed = millis() - start;
  if (elapsed >= interval + 330) {
    start = millis();
    interval = 8000 + (uint32_t)random(4001);
    elapsed = 0;
  }
  float openness = 1.0f;
  if (elapsed >= interval) {
    uint32_t b = elapsed - interval;
    if (b < 100) openness = 1.0f - b / 100.0f;
    else if (b < 200) openness = 0.0f;
    else openness = (b - 200) / 130.0f;
  }
  c.fillSprite(TFT_BLACK);
  const int w = 26 + (int)(4 * (1.0f - openness) + 0.5f);
  const int h = 5 + (int)(27 * openness + 0.5f);
  const int radius = (w < h ? w : h) / 2;
  if (openness > 0.95f) {
    c.fillEllipse(71, 122, 13, 16, CYAN);
    c.fillEllipse(169, 122, 13, 16, CYAN);
  } else {
    c.fillRoundRect(71 - w/2, 122 - h/2, w, h, radius, CYAN);
    c.fillRoundRect(169 - w/2, 122 - h/2, w, h, radius, CYAN);
  }
  c.fillRoundRect(106, 148, 28, 18, 9, CYAN);
}
