#include <WiFi.h>
#include <TFT_eSPI.h>
#include <time.h>
#include <Audio.h>

const char* ssid     = "xymtop";
const char* password = "12345678";

const char* tts_host = "192.168.137.1";
const int   tts_port = 5000;

TFT_eSPI tft = TFT_eSPI();
Audio    audio;

// ── 颜色 ──────────────────────────────────────────
#define C_BG       0x0820
#define C_SUIT     0xC618
#define C_VISOR    0x04FF
#define C_GOLD     0xFEA0
#define C_DARK     0x2104
#define C_STAR     0xFFFF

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
  tft.fillRoundRect(cx - 18, cy - 10, 36, 44, 8, C_SUIT);
  tft.fillCircle(cx, cy - 22, 22, C_SUIT);
  tft.fillCircle(cx, cy - 22, 16, C_VISOR);
  tft.fillCircle(cx - 5, cy - 28, 4, 0xAFFF);
  tft.fillRect(cx - 18, cy + 12, 36, 6, C_GOLD);
  tft.fillRoundRect(cx - 28, cy - 8, 12, 28, 5, C_SUIT);
  tft.fillRoundRect(cx + 16, cy - 8, 12, 28, 5, C_SUIT);
  tft.fillRoundRect(cx - 14, cy + 32, 12, 22, 5, C_SUIT);
  tft.fillRoundRect(cx + 2,  cy + 32, 12, 22, 5, C_SUIT);
  tft.drawCircle(cx, cy - 22, 22, C_GOLD);
  tft.drawCircle(cx, cy - 22, 16, C_GOLD);
  tft.fillCircle(cx - 5, cy - 22, 3, C_DARK);
  tft.fillCircle(cx + 5, cy - 22, 3, C_DARK);
  tft.fillCircle(cx - 4, cy - 23, 1, C_STAR);
  tft.fillCircle(cx + 6, cy - 23, 1, C_STAR);
  tft.fillRoundRect(cx + 18, cy - 5, 10, 20, 3, C_GOLD);
}

// ── 时间显示 ──────────────────────────────────────
int lastMin = -1;

void drawClock(struct tm* t) {
  char buf[9];
  sprintf(buf, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec);

  tft.fillRoundRect(10, 195, 220, 38, 10, C_DARK);
  tft.drawRoundRect(10, 195, 220, 38, 10, C_GOLD);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_GOLD, C_DARK);
  tft.setTextFont(4);
  tft.drawString(buf, 120, 214);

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

// ── NTP 超时同步 ──────────────────────────────────
unsigned long ntpStartMs = 0;
bool ntpDone = false;
bool ntpSuccess = false;

void startNTP() {
  Serial.println("[NTP] syncing time...");
  configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");
  ntpStartMs = millis();
  ntpDone = false;
  ntpSuccess = false;
}

void pollNTP() {
  if (ntpDone) return;

  struct tm t;
  if (getLocalTime(&t)) {
    ntpDone = true;
    ntpSuccess = true;
    Serial.print("[NTP] synced: ");
    Serial.printf("%04d-%02d-%02d %02d:%02d:%02d\n",
      t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
      t.tm_hour, t.tm_min, t.tm_sec);
    return;
  }

  unsigned long elapsed = millis() - ntpStartMs;
  if (elapsed < 10000 && elapsed % 1000 < 20) {
    Serial.print("[NTP] waiting... ");
    Serial.print(elapsed / 1000);
    Serial.print("s / 10s\n");
  }

  if (elapsed >= 10000) {
    ntpDone = true;
    ntpSuccess = false;
    Serial.println("[NTP] timeout! using build time");
  }
}

// ── TTS 报时 ──────────────────────────────────────
bool reportedThisSecond = false;
bool audioBusy = false;
unsigned long audioConnectStart = 0;

// 简化 URL 编码（处理中文 UTF-8 -> %XX）
void urlEncode(const char* in, char* out, size_t len) {
  size_t j = 0;
  for (int i = 0; in[i] && j < len - 4; i++) {
    unsigned char c = in[i];
    if (c >= 0x80) {
      if (j + 4 >= len) break;
      j += sprintf(out + j, "%%%02X", c);
    } else if (c == ' ') {
      out[j++] = '+';
    } else {
      out[j++] = c;
    }
  }
  out[j] = '\0';
}

void speakTime(struct tm* t) {
  char text[32];
  sprintf(text, "现在%d点%d分", t->tm_hour, t->tm_min);
  Serial.print("[TTS] text="); Serial.println(text);
  audioBusy = true;
  audioConnectStart = millis();
  audio.connecttospeech(text, "zh");
}

void checkReport(struct tm* t) {
  if (t->tm_sec % 10 == 0 && !reportedThisSecond && !audioBusy) {
    Serial.print("[TIME] trigger at ");
    Serial.printf("%02d:%02d:%02d\n", t->tm_hour, t->tm_min, t->tm_sec);
    speakTime(t);
    reportedThisSecond = true;
  }
  if (t->tm_sec % 10 == 1) {
    reportedThisSecond = false;
  }
}

// ── WiFi 状态监控 ─────────────────────────────────
unsigned long lastWiFiCheck = 0;

void checkWiFi() {
  unsigned long now = millis();
  if (now - lastWiFiCheck > 5000) {
    lastWiFiCheck = now;
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WIFI] disconnected! will auto-reconnect...");
    }
  }
}

// ── setup / loop ──────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("========================================");
  Serial.println("[BOOT] Starting...");
  Serial.println("========================================");

  // ── 屏幕初始化 ──
  Serial.println("[TFT] init...");
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(C_BG);

  initStars();
  drawStars();
  drawSpaceman(120, 100);
  Serial.println("[TFT] done");

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_SUIT, C_BG);
  tft.setTextFont(2);
  tft.drawString("Connecting...", 120, 214);

  // ── WiFi 连接 ──
  Serial.print("[WIFI] connecting to ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  int wcnt = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    wcnt++;
    Serial.print("[WIFI] waiting... (");
    Serial.print(wcnt);
    Serial.print(") status=");
    Serial.println(WiFi.status());
    if (wcnt > 60) {
      Serial.println("[WIFI] FAIL, resetting...");
      ESP.restart();
    }
  }

  Serial.print("[WIFI] connected! IP=");
  Serial.println(WiFi.localIP());
  Serial.print("[WIFI] gateway=");
  Serial.println(WiFi.gatewayIP());

  // ── 启动 NTP（非阻塞） ──
  startNTP();

  // ── I2S 音频初始化 ──
  Serial.println("[AUDIO] init I2S...");
  audio.setPinout(26, 25, 22);
  audio.setVolume(40);
  Serial.println("[AUDIO] volume=40");

  // ── 启动时先测试 beep ──
  Serial.println("[AUDIO] test beep...");
  audio.connecttospeech("888赫兹测试音", "zh");

  Serial.println("========================================");
  Serial.println("[READY] Entering loop (NTP in background)");
  Serial.println("========================================");
}

void loop() {
  // NTP 异步轮询（最多等10秒）
  pollNTP();

  // NTP 未同步时：每秒打印提示（但不放慢 loop）
  static unsigned long lastNtpHint = 0;
  if (!ntpDone && millis() - lastNtpHint > 5000) {
    lastNtpHint = millis();
    Serial.println("[NTP] still waiting for sync...");
  }

  struct tm t;
  if (getLocalTime(&t)) {
    drawClock(&t);
    checkReport(&t);
  }

  checkWiFi();

  // 音频超时保护：连接后 12 秒没收到任何数据则强制断开
  if (audioBusy && (millis() - audioConnectStart > 12000)) {
    Serial.println("[Audio] TIMEOUT - forcing stop");
    audio.stopSong();
    audioBusy = false;
  }

  audio.loop();
  delay(10);
}

// ── Audio 回调 ────────────────────────────────────
void audio_info(const char* info) {
  Serial.print("[Audio-info] "); Serial.println(info);
}

void audio_eof_mp3(const char* info) {
  Serial.print("[Audio] EOF: "); Serial.println(info);
  audioBusy = false;
}

void audio_showstreamtitle(const char* info) {
  Serial.print("[Audio-title] "); Serial.println(info);
}

void audio_lasthosturl(const char* info) {
  Serial.print("[Audio-url] "); Serial.println(info);
}

void audio_v1_callback(uint8_t *data, uint32_t len) {
  static int frames;
  frames++;
  if (frames == 1) { Serial.print("[Audio-PCM] first frame, len="); Serial.println(len); }
  if (frames >= 100 && frames % 500 == 0) { Serial.print("[Audio-PCM] frames="); Serial.println(frames); }
}
