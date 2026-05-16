#include <WiFi.h>
#include <TFT_eSPI.h>
#include <time.h>
#include <Audio.h>
#include <WebServer.h>

const char* ssid     = "xymtop";
const char* password = "12345678";

const char* tts_host = "192.168.137.1";
const int   tts_port = 5000;

TFT_eSPI tft = TFT_eSPI();
Audio    audio;
WebServer server(80);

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

// ── Web 控制页面 ──────────────────────────────────
int currentVolume = 40;

const char HTML_PAGE[] PROGMEM = R"=====(
<!DOCTYPE html>
<html lang="zh">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 音量控制</title>
<style>
  *{margin:0;padding:0;box-sizing:border-box}
  body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif;
       background:#0a0e27;color:#e0e6ff;min-height:100vh;
       display:flex;flex-direction:column;align-items:center;justify-content:center}
  .card{background:#131b47;border-radius:20px;padding:36px 40px;
        width:360px;box-shadow:0 8px 32px rgba(0,0,0,.5);
        border:1px solid #2a3a7a}
  h1{font-size:1.4rem;margin-bottom:8px;color:#f5c842}
  .ip{font-size:.8rem;color:#7a8cbb;margin-bottom:28px}
  .vol-wrap{display:flex;align-items:center;gap:14px;margin-bottom:10px}
  .vol-num{font-size:3rem;font-weight:700;color:#4ff;min-width:80px;text-align:center}
  .vol-unit{font-size:1.1rem;color:#7a8cbb}
  input[type=range]{-webkit-appearance:none;width:100%;height:6px;
    background:#2a3a7a;border-radius:3px;outline:none;margin-bottom:20px}
  input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;
    width:24px;height:24px;background:#4ff;border-radius:50%;cursor:pointer;box-shadow:0 0 10px #4ff}
  .preset-row{display:flex;gap:10px;flex-wrap:wrap}
  button{background:#1e2a5a;color:#e0e6ff;border:1px solid #3a4a8a;
         border-radius:10px;padding:8px 16px;cursor:pointer;font-size:.95rem;
         transition:background .2s,color .2s}
  button:hover{background:#4ff;color:#0a0e27}
  button:active{transform:scale(.96)}
  .divider{height:1px;background:#2a3a7a;margin:20px 0}
  .btn-test{background:#f5c842;color:#0a0e27;border-color:#f5c842;font-weight:600}
</style>
</head>
<body>
<div class="card">
  <h1>ESP32 音量控制</h1>
  <div class="ip" id="ipAddr">IP: --</div>
  <div class="vol-wrap">
    <div class="vol-num" id="volNum">40</div>
    <div class="vol-unit">/ 100</div>
  </div>
  <input type="range" id="volSlider" min="0" max="100" value="40">
  <div class="preset-row">
    <button onclick="setVol(0)">静音</button>
    <button onclick="setVol(20)">20</button>
    <button onclick="setVol(50)">50</button>
    <button onclick="setVol(80)">80</button>
    <button onclick="setVol(100)">100</button>
  </div>
  <div class="divider"></div>
  <button class="btn-test" onclick="testBeep()">播放测试音</button>
</div>
<script>
let vol = 40;
const slider = document.getElementById('volSlider');
const volNum = document.getElementById('volNum');
document.getElementById('ipAddr').textContent = 'IP: ' + location.hostname;

fetch('/volume').then(r=>r.json()).then(d=>{
  vol = d.volume;
  slider.value = vol;
  volNum.textContent = vol;
});

slider.addEventListener('input', e => {
  vol = +e.target.value;
  volNum.textContent = vol;
  fetch('/volume?n=' + vol).then(r=>r.json()).then(d=>{
    volNum.textContent = d.volume;
    slider.value = d.volume;
  });
});

function setVol(v) {
  vol = v;
  slider.value = v;
  volNum.textContent = v;
  fetch('/volume?n=' + v).then(r=>r.json()).then(d=>{
    volNum.textContent = d.volume;
    slider.value = d.volume;
  });
}

function testBeep() {
  fetch('/beep?freq=440&duration=500');
}
</script>
</body>
</html>
)=====";

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", HTML_PAGE);
}

void handleVolume() {
  if (server.hasArg("n")) {
    int v = server.arg("n").toInt();
    v = constrain(v, 0, 100);
    currentVolume = v;
    audio.setVolume(v);
    Serial.printf("[HTTP] volume set to %d\n", v);
  }
  char buf[32];
  sprintf(buf, "{\"volume\":%d}", currentVolume);
  server.send(200, "application/json", buf);
}

void handleBeep() {
  int freq = server.hasArg("freq") ? server.arg("freq").toInt() : 440;
  int duration = server.hasArg("duration") ? server.arg("duration").toInt() : 500;
  freq = constrain(freq, 100, 8000);
  duration = constrain(duration, 50, 5000);
  Serial.printf("[HTTP] beep freq=%d dur=%dms\n", freq, duration);
  char url[128];
  sprintf(url, "http://%s:%d/beep?freq=%d&duration=%d", tts_host, tts_port, freq, duration);
  audio.connecttohost(url);
  server.send(200, "text/plain", "ok");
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
  audio.setVolume(currentVolume);
  Serial.printf("[AUDIO] volume=%d\n", currentVolume);

  // ── 启动 Web 服务器 ──
  server.on("/", handleRoot);
  server.on("/volume", handleVolume);
  server.on("/beep", handleBeep);
  server.begin();
  Serial.print("[HTTP] server started at http://");
  Serial.println(WiFi.localIP());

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
  server.handleClient();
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
