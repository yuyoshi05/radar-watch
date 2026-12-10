/*
 * ドラゴンレーダー風 カメラ付きスマートウォッチ v2
 *
 * ハード構成:
 *   - Seeed Studio XIAO ESP32S3 Sense
 *   - Seeed Studio Round Display for XIAO
 *
 * 操作:
 *   タップするたびに  待機画面 → 時計 → カメラ → AirTag → 待機画面 … と切り替わる
 *   20秒触らないと待機画面に戻る
 *
 *   [待機]     オリジナルのおばけ（clock_face.h の drawIdleFace で変更できる）
 *   [時計]     手書き数字。長押しでタイマーへ
 *   [カメラ]   長押しで撮影して SD に IMG_xxxx.jpg で保存
 *   [AirTag]   登録タグ・AirTag等を赤い点で表示。近いほど中心に寄る
 *   [タイマー] 設定中: 右半分タップ +1分 / 左半分タップ -1分 / 長押しでスタート
 *              動作中: タップで一時停止・再開 / 長押しでリセット
 *              左右スワイプで時計に戻る。終了すると自動でタイマー画面が出て点滅する
 *
 * Arduino IDE 設定:
 *   - ボード: XIAO_ESP32S3 / PSRAM: "OPI PSRAM"
 *   - Partition Scheme: "Huge APP (3MB No OTA/1MB SPIFFS)"（BLE+WiFi+カメラで容量が大きいため）
 *   - ライブラリ: TFT_eSPI, I2C_BM8563
 *   - TFT_eSPI/User_Setup_Select.h で Setup66_Seeed_XIAO_Round.h を有効にする
 */

#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <TFT_eSPI.h>
#include <I2C_BM8563.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include "esp_camera.h"
#include "img_converters.h"
#include "clock_face.h"

// ================= 設定 =================
// Wi-Fi の設定は secrets.h に書く（このファイルには書かない）
// secrets_example.h をコピーして secrets.h という名前にし、中身を自分の Wi-Fi に書き換える。
// secrets.h は GitHub にアップロードしないこと。無い場合は時刻同期をせずに動く。
#if __has_include("secrets.h")
  #include "secrets.h"
#else
  const char* WIFI_SSID = "";
  const char* WIFI_PASS = "";
#endif
const long  GMT_OFFSET_SEC = 9 * 3600;

// 探したいBLEタグ（MACアドレスは小文字でも大文字でもOK）
// MACの調べ方: レーダー画面を開くとシリアルモニタに周囲の機器一覧が出る。
//              タグを本体に近づけて RSSI が一番大きいものがそれ
struct Target { const char* mac; const char* name; };
Target targets[] = {
  { "aa:bb:cc:dd:ee:ff", "KEY"    },
  // { "11:22:33:44:55:66", "WALLET" },
};
const int NUM_TARGETS = sizeof(targets) / sizeof(targets[0]);

// 距離推定のパラメータ（タグごとに実測して調整すると精度が上がる）
const float RSSI_AT_1M = -59.0;   // 1m離したときのRSSI
const float PATH_LOSS_N = 2.5;    // 環境係数（屋内 2.0〜3.5）

// ================= ピン =================
#define SD_CS_PIN      D2
#define TOUCH_INT_PIN  D7
#define TFT_BL_PIN     D6
#define TOUCH_ADDR     0x2E

#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  10
#define SIOD_GPIO_NUM  40
#define SIOC_GPIO_NUM  39
#define Y9_GPIO_NUM    48
#define Y8_GPIO_NUM    11
#define Y7_GPIO_NUM    12
#define Y6_GPIO_NUM    14
#define Y5_GPIO_NUM    16
#define Y4_GPIO_NUM    18
#define Y3_GPIO_NUM    17
#define Y2_GPIO_NUM    15
#define VSYNC_GPIO_NUM 38
#define HREF_GPIO_NUM  47
#define PCLK_GPIO_NUM  13

// ================= 色 =================
#define C_RADAR_BG    0x37E6
#define C_RADAR_GRID  0x1D03
#define C_RADAR_TEXT  0x0280
#define C_RADAR_DOT   0xFFE0
#define C_RADAR_MARK  0xF800
#define C_FINDMY      0xFC00   // オレンジ
#define C_RING_BG     0x2104   // 暗いグレー

TFT_eSPI tft;
TFT_eSprite canvas(&tft);
I2C_BM8563 rtc(I2C_BM8563_DEFAULT_ADDRESS, Wire);

enum Mode { MODE_IDLE, MODE_CLOCK, MODE_CAMERA, MODE_RADAR, MODE_TIMER };
const char* MODE_NAMES[] = { "", "CLOCK", "CAMERA", "AirTag", "TIMER" };
Mode mode = MODE_IDLE;

const uint32_t IDLE_TIMEOUT_MS = 20000;   // 触らずにこの時間たつと待機画面に戻る

bool sdOk = false, camOk = false;
int  nextImgNo = 1;

// =====================================================
//  タッチ（タップ / 長押し / 左右スワイプ）
// =====================================================
enum Gesture { G_NONE, G_TAP, G_LONG, G_SWIPE_L, G_SWIPE_R };
int tapX = 0, tapY = 0;

bool readTouchXY(int& x, int& y) {
  if (digitalRead(TOUCH_INT_PIN) != LOW) return false;
  uint8_t b[5] = {0};
  Wire.requestFrom((uint8_t)TOUCH_ADDR, (uint8_t)5);
  int n = 0;
  while (Wire.available() && n < 5) b[n++] = Wire.read();
  if (n < 5 || b[0] != 0x01) return false;
  x = b[2];
  y = b[4];
  return true;
}

Gesture readGesture() {
  static bool down = false, longFired = false;
  static uint32_t downAt = 0;
  static int sx, sy, lx, ly;

  int x, y;
  bool p = readTouchXY(x, y);
  uint32_t now = millis();

  if (p && !down) {
    down = true; longFired = false; downAt = now;
    sx = lx = x; sy = ly = y;
  } else if (p && down) {
    lx = x; ly = y;
    bool still = abs(lx - sx) < 20 && abs(ly - sy) < 20;
    if (!longFired && still && now - downAt > 800) {
      longFired = true;
      tapX = sx; tapY = sy;
      return G_LONG;
    }
  } else if (!p && down) {
    down = false;
    if (longFired) return G_NONE;
    int dx = lx - sx, dy = ly - sy;
    if (abs(dx) > 50 && abs(dx) > abs(dy)) return dx < 0 ? G_SWIPE_L : G_SWIPE_R;
    if (now - downAt > 30) { tapX = sx; tapY = sy; return G_TAP; }
  }
  return G_NONE;
}

// =====================================================
//  共通
// =====================================================
void showCenterText(const char* msg, uint16_t color, int font = 4) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(color, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(msg, 120, 120, font);
}

void syncTimeByNTP() {
  if (strlen(WIFI_SSID) == 0) return;
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 8000) delay(200);
  if (WiFi.status() == WL_CONNECTED) {
    configTime(GMT_OFFSET_SEC, 0, "ntp.nict.jp", "pool.ntp.org");
    struct tm ti;
    if (getLocalTime(&ti, 5000)) {
      I2C_BM8563_TimeTypeDef t = { (int8_t)ti.tm_hour, (int8_t)ti.tm_min, (int8_t)ti.tm_sec };
      I2C_BM8563_DateTypeDef d = { (int8_t)ti.tm_wday, (int8_t)(ti.tm_mon + 1),
                                   (int8_t)ti.tm_mday, (int16_t)(ti.tm_year + 1900) };
      rtc.setTime(&t);
      rtc.setDate(&d);
    }
  }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

// =====================================================
//  時計
// =====================================================
void drawClock() {
  I2C_BM8563_TimeTypeDef t;
  I2C_BM8563_DateTypeDef d;
  rtc.getTime(&t);
  rtc.getDate(&d);
  ClockInfo info = { d.year, d.month, d.date, d.weekDay,
                     t.hours, t.minutes, t.seconds, millis() };
  drawClockFace(canvas, info);
  canvas.pushSprite(0, 0);
}

// =====================================================
//  タイマー
// =====================================================
enum TimerState { T_SET, T_RUN, T_PAUSE, T_DONE };
TimerState tState = T_SET;
uint32_t tSetSec = 3 * 60;     // 設定時間
uint32_t tEndAt = 0;           // 終了予定 millis
uint32_t tRemainMs = 0;        // 一時停止中の残り

uint32_t timerRemainMs() {
  if (tState == T_RUN) {
    const int32_t remaining = (int32_t)(tEndAt - millis());
    return remaining > 0 ? (uint32_t)remaining : 0;
  }
  if (tState == T_PAUSE) return tRemainMs;
  if (tState == T_SET)   return tSetSec * 1000;
  return 0;
}

// 残り割合のリングを描く（真上から時計回り）
void drawRing(float frac, uint16_t col) {
  const int R = 118, IR = 102;
  canvas.drawSmoothArc(120, 120, R, IR, 0, 360, C_RING_BG, TFT_BLACK, false);
  if (frac <= 0) return;
  int span = max(1, (int)(frac * 360));
  int start = 180, end = start + span;   // 真上=180度
  if (end <= 360) {
    canvas.drawSmoothArc(120, 120, R, IR, start, end, col, TFT_BLACK, true);
  } else {
    canvas.drawSmoothArc(120, 120, R, IR, start, 360, col, TFT_BLACK, false);
    canvas.drawSmoothArc(120, 120, R, IR, 0, end - 360, col, TFT_BLACK, false);
  }
}

void handleTimerGesture(Gesture g) {
  switch (tState) {
    case T_SET:
      if (g == G_TAP) {
        if (tapX >= 120) tSetSec = (tSetSec < 99 * 60 ? tSetSec + 60 : tSetSec);
        else             tSetSec = (tSetSec > 60 ? tSetSec - 60 : 60);
      } else if (g == G_LONG) {
        tEndAt = millis() + tSetSec * 1000;
        tState = T_RUN;
      }
      break;
    case T_RUN:
      if (g == G_TAP)  { tRemainMs = timerRemainMs(); tState = T_PAUSE; }
      if (g == G_LONG) tState = T_SET;
      break;
    case T_PAUSE:
      if (g == G_TAP)  { tEndAt = millis() + tRemainMs; tState = T_RUN; }
      if (g == G_LONG) tState = T_SET;
      break;
    case T_DONE:
      if (g == G_TAP || g == G_LONG) tState = T_SET;
      break;
  }
}

void drawTimer() {
  uint32_t now = millis();

  if (tState == T_DONE) {
    bool on = (now / 300) % 2 == 0;
    canvas.fillSprite(on ? TFT_RED : TFT_BLACK);
    canvas.setTextDatum(MC_DATUM);
    canvas.setTextColor(on ? TFT_WHITE : TFT_RED);
    canvas.drawString("TIME UP", 120, 110, 4);
    canvas.setTextColor(TFT_WHITE);
    canvas.drawString("TAP TO RESET", 120, 150, 2);
    canvas.pushSprite(0, 0);
    return;
  }

  uint32_t remain = timerRemainMs();
  float frac = (float)remain / (tSetSec * 1000.0f);

  // 残り割合で色が変わる
  uint16_t col = frac > 0.5 ? TFT_GREEN : frac > 0.2 ? TFT_YELLOW : TFT_RED;

  canvas.fillSprite(TFT_BLACK);
  drawRing(frac, col);

  // 先端の丸（動いていることがわかるように）
  if (tState != T_SET && frac > 0) {
    float a = (frac * 360 - 90) * DEG_TO_RAD;
    canvas.fillCircle(120 + cos(a) * 110, 120 + sin(a) * 110, 6, TFT_WHITE);
  }

  // 残り時間
  uint32_t s = (remain + 999) / 1000;
  char buf[12];
  snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  canvas.setTextDatum(MC_DATUM);
  bool blink = tState == T_PAUSE && (now / 500) % 2;
  canvas.setTextColor(blink ? C_RING_BG : col);
  canvas.drawString(buf, 120, 112, 7);

  // 操作ガイド
  canvas.setTextColor(TFT_LIGHTGREY);
  if (tState == T_SET) {
    canvas.drawString("<  -1     +1  >", 120, 160, 2);
    canvas.drawString("HOLD: START", 120, 180, 2);
  } else if (tState == T_RUN) {
    canvas.drawString("TAP: PAUSE", 120, 165, 2);
  } else {
    canvas.drawString("PAUSED", 120, 165, 2);
  }
  canvas.pushSprite(0, 0);
}

// 別画面にいてもタイマー終了を検知
bool checkTimerDone() {
  if (tState == T_RUN && timerRemainMs() == 0) {
    tState = T_DONE;
    return true;
  }
  return false;
}

// =====================================================
//  BLE レーダー
// =====================================================
enum TagKind { K_TARGET, K_FINDMY, K_OTHER };
struct Seen {
  bool used;
  char mac[18];
  TagKind kind;
  int targetIdx;
  float rssi;
  uint32_t last;
};
const int MAX_SEEN = 40;
Seen seen[MAX_SEEN];
portMUX_TYPE seenMux = portMUX_INITIALIZER_UNLOCKED;

BLEScan* bleScan = nullptr;
volatile bool scanning = false;

#include <esp_arduino_version.h>
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onScanDone(BLEScanResults*) { scanning = false; }
#else
void onScanDone(BLEScanResults) { scanning = false; }
#endif

class ScanCB : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice adv) override {
    char mac[18];
    strncpy(mac, adv.getAddress().toString().c_str(), 17);
    mac[17] = 0;
    int rssi = adv.getRSSI();

    TagKind kind = K_OTHER;
    int tIdx = -1;
    for (int i = 0; i < NUM_TARGETS; i++) {
      if (strcasecmp(mac, targets[i].mac) == 0) { kind = K_TARGET; tIdx = i; break; }
    }
    if (kind == K_OTHER && adv.haveManufacturerData()) {
      auto md = adv.getManufacturerData();
      // Apple(0x004C) + Find My(0x12) = AirTag などの探す機器
      if (md.length() >= 3 && (uint8_t)md[0] == 0x4C && (uint8_t)md[1] == 0x00 &&
          (uint8_t)md[2] == 0x12) kind = K_FINDMY;
    }

    portENTER_CRITICAL(&seenMux);
    int slot = -1, freeSlot = -1;
    for (int i = 0; i < MAX_SEEN; i++) {
      if (seen[i].used && strcmp(seen[i].mac, mac) == 0) { slot = i; break; }
      if (!seen[i].used && freeSlot < 0) freeSlot = i;
    }
    if (slot >= 0) {
      seen[slot].rssi = seen[slot].rssi * 0.7f + rssi * 0.3f;   // 平滑化
      seen[slot].last = millis();
    } else if (freeSlot >= 0) {
      Seen& s = seen[freeSlot];
      s.used = true; strcpy(s.mac, mac);
      s.kind = kind; s.targetIdx = tIdx;
      s.rssi = rssi; s.last = millis();
    }
    portEXIT_CRITICAL(&seenMux);
  }
};

void initBLE() {
  BLEDevice::init("");
  bleScan = BLEDevice::getScan();
  bleScan->setAdvertisedDeviceCallbacks(new ScanCB(), true);   // 重複も受け取る（RSSI更新のため）
  bleScan->setActiveScan(false);
  bleScan->setInterval(100);
  bleScan->setWindow(99);
}

void updateScan() {
  if (!scanning) {
    bleScan->clearResults();               // メモリを溜めない
    scanning = true;
    bleScan->start(5, onScanDone, false);  // 5秒ごとに区切ってスキャン
  }
}

void stopScan() {
  if (scanning) { bleScan->stop(); scanning = false; }
}

float rssiToMeters(float rssi) {
  return pow(10.0f, (RSSI_AT_1M - rssi) / (10.0f * PATH_LOSS_N));
}

// 距離(m) → 画面上の半径（対数スケール 0.3m〜15m → 半径 6〜88px）
int metersToRadius(float m) {
  m = constrain(m, 0.3f, 15.0f);
  return 6 + (int)(82 * log10(m / 0.3f) / log10(15.0f / 0.3f));
}

uint32_t macHash(const char* s) {
  uint32_t h = 2166136261u;
  while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
  return h;
}

// スケッチのレーダー盤面（緑の円・灰色の同心円・目盛り付きの十字）
void drawRadarBase() {
  const uint16_t GREEN = canvas.color565(0, 160, 0);
  const uint16_t GRAY  = canvas.color565(128, 128, 128);
  const uint16_t BLACK = TFT_BLACK;

  canvas.fillSprite(BLACK);
  canvas.fillCircle(120, 120, 115, GREEN);        // 外周の黒い縁を残して緑で塗る

  // 灰色の同心円（外から内へ 8本）
  for (int k = 8; k >= 1; k--) {
    int r = k * 11;
    canvas.fillCircle(120, 120, r, GRAY);
    canvas.fillCircle(120, 120, r - 3, GREEN);
  }

  // 十字線
  const int L = 90;
  canvas.fillRect(120 - L, 119, L * 2 + 1, 3, BLACK);
  canvas.fillRect(119, 120 - L, 3, L * 2 + 1, BLACK);
  // 十字の目盛り
  for (int d = -84; d <= 84; d += 7) {
    int len = (d % 35 == 0) ? 5 : 3;
    canvas.drawFastVLine(120 + d, 120 - len, len * 2 + 1, BLACK);
    canvas.drawFastHLine(120 - len, 120 + d, len * 2 + 1, BLACK);
  }

  // 外周の切り欠き（上下は線、左右は四角）
  canvas.fillRect(119, 0, 3, 10, BLACK);
  canvas.fillRect(119, 230, 3, 10, BLACK);
  canvas.fillRect(0, 115, 9, 11, BLACK);
  canvas.fillRect(231, 115, 9, 11, BLACK);
}

void drawBleRadar() {
  uint32_t now = millis();
  drawRadarBase();

  Seen copy[MAX_SEEN];
  portENTER_CRITICAL(&seenMux);
  for (int i = 0; i < MAX_SEEN; i++) {
    if (seen[i].used && now - seen[i].last > 10000) seen[i].used = false;   // 10秒見えなければ消す
    copy[i] = seen[i];
  }
  portEXIT_CRITICAL(&seenMux);

  // 見つけたもの（登録タグ・AirTag等）を赤い点で表示
  for (int i = 0; i < MAX_SEEN; i++) {
    const Seen& s = copy[i];
    if (!s.used || s.kind == K_OTHER) continue;
    int r = metersToRadius(rssiToMeters(s.rssi));
    // 方向は測れないので、機器ごとに固定の角度に置く
    float ang = (s.kind == K_TARGET)
                  ? (s.targetIdx * 360.0f / NUM_TARGETS - 45) * DEG_TO_RAD
                  : (macHash(s.mac) % 360) * DEG_TO_RAD;
    int x = 120 + cos(ang) * r, y = 120 + sin(ang) * r;
    bool pulse = (now / 400) % 2;
    canvas.fillCircle(x, y, pulse ? 7 : 6, TFT_RED);
  }
  canvas.pushSprite(0, 0);
}

// シリアルに周囲の機器一覧を出す（タグのMAC調べ用）
void dumpSeenToSerial() {
  static uint32_t last = 0;
  if (millis() - last < 3000) return;
  last = millis();
  Serial.println("---- BLE devices (MAC / RSSI / kind) ----");
  portENTER_CRITICAL(&seenMux);
  Seen copy[MAX_SEEN];
  memcpy(copy, seen, sizeof(seen));
  portEXIT_CRITICAL(&seenMux);
  for (auto& s : copy) {
    if (!s.used) continue;
    Serial.printf("%s  %4d  %s\n", s.mac, (int)s.rssi,
                  s.kind == K_TARGET ? "TARGET" : s.kind == K_FINDMY ? "FindMy" : "");
  }
}

// =====================================================
//  カメラ
// =====================================================
bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer   = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM;  c.pin_d1 = Y3_GPIO_NUM;
  c.pin_d2 = Y4_GPIO_NUM;  c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM;  c.pin_d5 = Y7_GPIO_NUM;
  c.pin_d6 = Y8_GPIO_NUM;  c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM;
  c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM;
  c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM;
  c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM;
  c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_RGB565;
  c.frame_size   = FRAMESIZE_240X240;
  c.fb_location  = CAMERA_FB_IN_PSRAM;
  c.fb_count     = 2;
  c.grab_mode    = CAMERA_GRAB_LATEST;
  if (esp_camera_init(&c) != ESP_OK) return false;
  sensor_t* s = esp_camera_sensor_get();
  s->set_vflip(s, 1);
  s->set_hmirror(s, 0);
  return true;
}

void drawPreview() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) return;
  tft.setSwapBytes(false);   // 色がおかしければ true に
  tft.pushImage(0, 0, 240, 240, (uint16_t*)fb->buf);
  esp_camera_fb_return(fb);
}

void findNextImageNo() {
  char path[24];
  while (nextImgNo < 10000) {
    snprintf(path, sizeof(path), "/IMG_%04d.jpg", nextImgNo);
    if (!SD.exists(path)) break;
    nextImgNo++;
  }
}

void takePhoto() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { showCenterText("CAM ERR", TFT_RED); delay(800); return; }
  tft.setSwapBytes(false);
  tft.pushImage(0, 0, 240, 240, (uint16_t*)fb->buf);

  if (!sdOk) { esp_camera_fb_return(fb); showCenterText("NO SD", TFT_RED); delay(1000); return; }

  uint8_t* jpg = nullptr;
  size_t jpgLen = 0;
  bool ok = frame2jpg(fb, 80, &jpg, &jpgLen);
  esp_camera_fb_return(fb);
  if (!ok) { showCenterText("JPEG ERR", TFT_RED); delay(1000); return; }

  char path[24];
  snprintf(path, sizeof(path), "/IMG_%04d.jpg", nextImgNo);
  File f = SD.open(path, FILE_WRITE);
  if (f) {
    f.write(jpg, jpgLen);
    f.close();
    showCenterText(path + 1, TFT_GREEN);
    nextImgNo++;
  } else {
    showCenterText("SAVE ERR", TFT_RED);
  }
  free(jpg);
  delay(1000);
}

// =====================================================
//  画面切り替え
// =====================================================
void setMode(Mode m) {
  if (mode == MODE_RADAR && m != MODE_RADAR) stopScan();
  mode = m;
  if (m != MODE_IDLE) {
    showCenterText(MODE_NAMES[m], TFT_WHITE);
    delay(250);
  }
  if (m == MODE_CAMERA && !camOk) {
    showCenterText("NO CAMERA", TFT_RED);
    delay(800);
  }
}

// タップで 待機 → 時計 → カメラ → AirTag → 待機 …
Mode nextMode(Mode m) {
  switch (m) {
    case MODE_IDLE:   return MODE_CLOCK;
    case MODE_CLOCK:  return MODE_CAMERA;
    case MODE_CAMERA: return MODE_RADAR;
    default:          return MODE_IDLE;
  }
}

void drawIdle() {
  I2C_BM8563_TimeTypeDef t;
  I2C_BM8563_DateTypeDef d;
  rtc.getTime(&t);
  rtc.getDate(&d);
  ClockInfo info = { d.year, d.month, d.date, d.weekDay,
                     t.hours, t.minutes, t.seconds, millis() };
  drawIdleFace(canvas, info);
  canvas.pushSprite(0, 0);
}

// =====================================================
//  setup / loop
// =====================================================
void setup() {
  Serial.begin(115200);
  pinMode(TOUCH_INT_PIN, INPUT_PULLUP);
  pinMode(TFT_BL_PIN, OUTPUT);
  digitalWrite(TFT_BL_PIN, HIGH);

  tft.init();
  tft.setRotation(0);
  showCenterText("...", TFT_WHITE);

  canvas.setColorDepth(16);
  canvas.createSprite(240, 240);

  Wire.begin();
  rtc.begin();
  syncTimeByNTP();

  sdOk = SD.begin(SD_CS_PIN);
  if (sdOk) findNextImageNo();
  camOk = initCamera();
  initBLE();

  Serial.printf("SD:%d CAM:%d next:%d\n", sdOk, camOk, nextImgNo);
}

void loop() {
  Gesture g = readGesture();
  static uint32_t lastActivity = 0;
  if (g != G_NONE) lastActivity = millis();

  if (checkTimerDone()) { setMode(MODE_TIMER); return; }

  // しばらく触らなければ待機画面へ（タイマー画面は除く）
  if (mode != MODE_IDLE && mode != MODE_TIMER && millis() - lastActivity > IDLE_TIMEOUT_MS) {
    setMode(MODE_IDLE);
    return;
  }

  static uint32_t lastDraw = 0;
  bool frame = millis() - lastDraw > 66;   // 約15fps
  if (frame) lastDraw = millis();

  switch (mode) {
    case MODE_IDLE:
      if (g == G_TAP) { setMode(nextMode(mode)); return; }
      if (frame) drawIdle();
      break;

    case MODE_CLOCK:
      if (g == G_TAP)  { setMode(nextMode(mode)); return; }
      if (g == G_LONG) { setMode(MODE_TIMER); return; }   // 長押しでタイマー
      if (frame) drawClock();
      break;

    case MODE_CAMERA:
      if (g == G_TAP)  { setMode(nextMode(mode)); return; }
      if (g == G_LONG && camOk) { takePhoto(); break; }            // 長押しで撮影
      if (camOk) drawPreview();
      break;

    case MODE_RADAR:
      if (g == G_TAP) { setMode(nextMode(mode)); return; }
      updateScan();
      dumpSeenToSerial();
      if (frame) drawBleRadar();
      break;

    case MODE_TIMER:
      if (g == G_SWIPE_L || g == G_SWIPE_R) { setMode(MODE_CLOCK); lastActivity = millis(); return; }
      if (g != G_NONE) handleTimerGesture(g);
      if (frame) drawTimer();
      break;
  }
}
