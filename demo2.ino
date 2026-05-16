#include <WiFi.h>
#include <TFT_eSPI.h>
#include <time.h>

const char* ssid     = "xymtop";
const char* password = "12345678";

TFT_eSPI tft = TFT_eSPI();

// ── 颜色 ──────────────────────────────────────────
#define C_BG       0x0820  // 深空蓝
#define C_SUIT     0xC618  // 宇航服白灰
#define C_VISOR    0x04FF  // 头盔玻璃蓝
#define C_GOLD     0xFEA0  // 金色细节
#define C_DARK     0x2104  // 暗色
#define C_STAR     0xFFFF  // 星星白

// ── 星星 ─────────────────────────────────────────
struct Star { int16_t x, y; uint8_t r; };
#define N_STARS 40
Star stars[N_STARS];

void initStars() {
  randomSeed(42);
  for (int i = 0; i < N_STARS; i++) {
    stars[i] = { (int16_t)random(240), (int16_t)random(180), (uint8_t)random(1, 3) };
  }
}

void drawStars() {
  for (int i = 0; i < N_STARS; i++)
    tft.fillCircle(stars[i].x, stars[i].y, stars[i].r, C_STAR);
}

// ── 太空人 ────────────────────────────────────────
void drawSpaceman(int cx, int cy) {
  // 身体
  tft.fillRoundRect(cx - 18, cy - 10, 36, 44, 8, C_SUIT);
  // 头盔外壳
  tft.fillCircle(cx, cy - 22, 22, C_SUIT);
  // 头盔玻璃
  tft.fillCircle(cx, cy - 22, 16, C_VISOR);
  // 玻璃高光
  tft.fillCircle(cx - 5, cy - 28, 4, 0xAFFF);
  // 腰带
  tft.fillRect(cx - 18, cy + 12, 36, 6, C_GOLD);
  // 左臂
  tft.fillRoundRect(cx - 28, cy - 8, 12, 28, 5, C_SUIT);
  // 右臂
  tft.fillRoundRect(cx + 16, cy - 8, 12, 28, 5, C_SUIT);
  // 左腿
  tft.fillRoundRect(cx - 14, cy + 32, 12, 22, 5, C_SUIT);
  // 右腿
  tft.fillRoundRect(cx + 2,  cy + 32, 12, 22, 5, C_SUIT);
  // 头盔边框
  tft.drawCircle(cx, cy - 22, 22, C_GOLD);
  tft.drawCircle(cx, cy - 22, 16, C_GOLD);
  // 眼睛
  tft.fillCircle(cx - 5, cy - 22, 3, C_DARK);
  tft.fillCircle(cx + 5, cy - 22, 3, C_DARK);
  // 眼睛高光
  tft.fillCircle(cx - 4, cy - 23, 1, C_STAR);
  tft.fillCircle(cx + 6, cy - 23, 1, C_STAR);
  // 背包
  tft.fillRoundRect(cx + 18, cy - 5, 10, 20, 3, C_GOLD);
}

// ── 时间显示 ──────────────────────────────────────
int lastMin = -1;

void drawClock(struct tm* t) {
  char buf[9];
  sprintf(buf, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec);

  // 时间背景胶囊
  tft.fillRoundRect(10, 195, 220, 38, 10, C_DARK);
  tft.drawRoundRect(10, 195, 220, 38, 10, C_GOLD);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_GOLD, C_DARK);
  tft.setTextFont(4);
  tft.drawString(buf, 120, 214);

  // 日期（分钟变化时才刷新）
  if (t->tm_min != lastMin) {
    lastMin = t->tm_min;
    char date[20];
    sprintf(date, "%04d-%02d-%02d %s",
      t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
      (const char*[]){"Sun","Mon","Tue","Wed","Thu","Fri","Sat"}[t->tm_wday]);
    tft.fillRect(0, 240, 240, 20, C_BG);
    tft.setTextFont(1);
    tft.setTextColor(0x8410, C_BG);
    tft.drawString(date, 120, 250);
  }
}

// ── setup / loop ──────────────────────────────────
void setup() {
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(C_BG);

  initStars();
  drawStars();
  drawSpaceman(120, 100);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_SUIT, C_BG);
  tft.setTextFont(2);
  tft.drawString("Connecting...", 120, 214);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(300);

  configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");

  // 等待时间同步
  struct tm t;
  while (!getLocalTime(&t)) delay(500);

  // 重绘背景（覆盖 Connecting 文字）
  tft.fillRoundRect(10, 195, 220, 38, 10, C_DARK);
}

void loop() {
  struct tm t;
  if (getLocalTime(&t)) drawClock(&t);
  delay(1000);
}
