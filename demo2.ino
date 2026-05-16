#include <WiFi.h>
#include <TFT_eSPI.h>
#include <HTTPClient.h>
#include <driver/i2s.h>
#include <time.h>

// ════════════════════════════════════════════════════════════
//  WiFi 配置
// ════════════════════════════════════════════════════════════
const char* ssid     = "xymtop";
const char* password = "12345678";

const char* rec_host = "192.168.1.5";
const int   rec_port = 5001;

// ════════════════════════════════════════════════════════════
//  颜色主题
// ════════════════════════════════════════════════════════════
#define C_BG        0x0A12        // 深空黑蓝
#define C_BG2       0x0510         // 更深背景
#define C_ORB_CORE  0x03FF         // 光球核心（亮青）
#define C_ORB_GLOW  0x01CF         // 光球外晕
#define C_ORB_RING1 0x00DA         // 第一圈光环
#define C_ORB_RING2 0x006A         // 第二圈光环
#define C_ORB_RING3 0x0029         // 第三圈光环
#define C_GOLD      0xFEA0
#define C_TEXT      0xADF7
#define C_DIM       0x4208
#define C_REC       0xF800
#define C_WARN      0xFD20
#define C_WAVE      0x07E0
#define C_WHITE     0xFFFF

// ════════════════════════════════════════════════════════════
//  I2S 麦克风配置
// ════════════════════════════════════════════════════════════
#define I2S_MIC_SCK   GPIO_NUM_32
#define I2S_MIC_WS    GPIO_NUM_33
#define I2S_MIC_SD    GPIO_NUM_34
#define I2S_PORT      I2S_NUM_0
#define SAMPLE_RATE   8000
#define DMA_BUF_LEN   128
#define DMA_BUF_COUNT 8
#define MIC_GAIN      2

// ════════════════════════════════════════════════════════════
//  光球参数
// ════════════════════════════════════════════════════════════
#define ORB_CX      120            // 圆心 X
#define ORB_CY      145            // 圆心 Y（屏幕中上部）
#define ORB_R_MIN   30             // 核心最小半径
#define ORB_R_MAX   68             // 核心最大半径（含光晕）

// ════════════════════════════════════════════════════════════
//  波形条参数（光球两侧微型波形）
// ════════════════════════════════════════════════════════════
#define MINI_WAVE_BARS  8
#define MINI_WAVE_H     55
#define MINI_WAVE_W     4
#define MINI_WAVE_GAP   2

// ════════════════════════════════════════════════════════════
//  按键
// ════════════════════════════════════════════════════════════
#define BTN_REC_GPIO GPIO_NUM_0

// ════════════════════════════════════════════════════════════
//  全局对象
// ════════════════════════════════════════════════════════════
TFT_eSPI tft = TFT_eSPI();
HTTPClient http;

// ════════════════════════════════════════════════════════════
//  状态
// ════════════════════════════════════════════════════════════
enum RecState { IDLE, RECORDING, ERROR };
RecState recState = IDLE;

static int16_t mic_buf[DMA_BUF_LEN * DMA_BUF_COUNT];
static uint8_t pcm_frame_buf[4096];

// 音频电平（用于光球脉动）
static float g_rms = 0.0f;
static float g_rms_smooth = 0.0f;

// 迷你波形（两侧各8根，共16根）
static float wave_heights[MINI_WAVE_BARS];
static int   wave_head = 0;

// 统计
static uint32_t frameCount = 0;
static uint32_t totalUploadBytes = 0;
static unsigned long recStartMs = 0;
static unsigned long lastBtnPressMs = 0;
static unsigned long lastWiFiCheck = 0;
static int           rssi = 0;

// NTP
static bool ntpDone = false;
static bool firstDraw = true;
static unsigned long lastNtpPrint = 0;

// ════════════════════════════════════════════════════════════
//  I2S 麦克风初始化
// ════════════════════════════════════════════════════════════
void initI2SMic() {
    i2s_config_t cfg = {
        .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate          = SAMPLE_RATE,
        .bits_per_sample      = (i2s_bits_per_sample_t)16,
        .channel_format       = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count        = DMA_BUF_COUNT,
        .dma_buf_len          = DMA_BUF_LEN,
        .use_apll             = false,
        .tx_desc_auto_clear   = false,
        .fixed_mclk           = 0,
    };
    i2s_pin_config_t pin = {
        .bck_io_num    = I2S_MIC_SCK,
        .ws_io_num     = I2S_MIC_WS,
        .data_out_num  = I2S_PIN_NO_CHANGE,
        .data_in_num   = I2S_MIC_SD,
    };
    i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
    i2s_set_pin(I2S_PORT, &pin);
    Serial.println("[I2S] Mic ready");
}

// ════════════════════════════════════════════════════════════
//  读取麦克风数据，更新 RMS 和波形
// ════════════════════════════════════════════════════════════
size_t readMicFrame(uint8_t* out_buf, size_t max_len) {
    size_t bytes_read = 0;
    i2s_read(I2S_PORT, mic_buf, sizeof(mic_buf), &bytes_read, portMAX_DELAY);
    if (bytes_read == 0) return 0;

    int samples = bytes_read / sizeof(int16_t);
    int out_idx = 0;
    int64_t sum_sq = 0;

    for (int i = 0; i < samples; i++) {
        int32_t s = (int32_t)mic_buf[i] * MIC_GAIN;
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        sum_sq += (int64_t)s * s;
        if (out_idx + 1 < max_len) {
            out_buf[out_idx++] = (uint8_t)(s & 0xFF);
            out_buf[out_idx++] = (uint8_t)((s >> 8) & 0xFF);
        }
    }

    g_rms = sqrtf((float)sum_sq / samples) / 32768.0f;
    // 平滑衰减
    g_rms_smooth = g_rms_smooth * 0.7f + g_rms * 0.3f;

    // 更新迷你波形
    wave_heights[wave_head] = g_rms;
    wave_head = (wave_head + 1) % MINI_WAVE_BARS;

    return out_idx;
}

// ════════════════════════════════════════════════════════════
//  HTTP
// ════════════════════════════════════════════════════════════
bool uploadFrame(const uint8_t* data, size_t len) {
    if (WiFi.status() != WL_CONNECTED) return false;
    http.begin(String("http://") + rec_host + ":" + rec_port + "/record");
    http.addHeader("Content-Type", "application/octet-stream");
    http.setTimeout(5000);
    int code = http.POST((uint8_t*)data, len);
    http.end();
    return code == 200;
}

String sendCmd(const char* cmd) {
    if (WiFi.status() != WL_CONNECTED) return "ERR_WIFI";
    http.begin(String("http://") + rec_host + ":" + rec_port + "/record?cmd=" + cmd);
    http.setTimeout(5000);
    int code = http.GET();
    String r = (code == 200) ? http.getString() : String("ERR_") + code;
    http.end();
    return r;
}

// ════════════════════════════════════════════════════════════
//  NTP
// ════════════════════════════════════════════════════════════
void startNTP() {
    configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");
}

void pollNTP() {
    if (ntpDone) return;
    struct tm t;
    if (getLocalTime(&t)) {
        ntpDone = true;
        Serial.printf("[NTP] %04d-%02d-%02d %02d:%02d:%02d\n",
            t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
            t.tm_hour, t.tm_min, t.tm_sec);
    }
}

// ════════════════════════════════════════════════════════════
//  按键
// ════════════════════════════════════════════════════════════
bool wasButtonPressed() {
    if (gpio_get_level(BTN_REC_GPIO) == 0) {
        if (millis() - lastBtnPressMs > 500) {
            lastBtnPressMs = millis();
            return true;
        }
    }
    return false;
}

// ════════════════════════════════════════════════════════════
//  WiFi
// ════════════════════════════════════════════════════════════
void checkWiFi() {
    unsigned long now = millis();
    if (now - lastWiFiCheck > 5000) {
        lastWiFiCheck = now;
        rssi = WiFi.RSSI();
    }
}

// ════════════════════════════════════════════════════════════
//  ── 绘图工具 ──────────────────────────────────────────────

// 画一个圆（中心 + 半径）
inline void drawOrbCircle(int cx, int cy, int r, uint16_t color) {
    tft.drawCircle(cx, cy, r, color);
}

// 填充圆（中心 + 半径）
inline void drawOrbFill(int cx, int cy, int r, uint16_t color) {
    tft.fillCircle(cx, cy, r, color);
}

// ════════════════════════════════════════════════════════════
//  ── Gemini 光球（核心）─────────────────────────────────────
//
//  原理：
//  - 核心是一个实心圆，根据 RMS 音量实时改变半径（呼吸效果）
//  - 周围有 3 层环形光环，根据正弦函数随时间 + 音量脉动
//  - 待机时：所有元素缓慢自呼吸（sin 波）
//  - 录音时：音量驱动脉动强度 + 闪烁红边
// ════════════════════════════════════════════════════════════
void drawGeminiOrb() {
    unsigned long ms = millis();

    // ── 计算动画参数 ──
    float t = ms * 0.001f;           // 秒为单位的动画时间

    // 待机呼吸：核心缓慢放大缩小
    float idle_pulse = (sinf(t * 1.5f) * 0.5f + 0.5f) * 0.15f;

    // 音量驱动：基于 RMS 音量放大
    float audio_boost = g_rms_smooth * 0.4f;

    // 录音指示闪烁（0.5s 半周期）
    unsigned long blink_half = (ms / 500) % 2;
    bool rec_blink = (recState == RECORDING) && blink_half;

    // ── 第3层光环（最外圈）─────────────────────────────────
    float r3 = ORB_R_MAX + 12.0f + sinf(t * 1.0f) * 6.0f + audio_boost * 20.0f;
    uint16_t c3 = rec_blink ? C_REC : C_ORB_RING3;
    drawOrbCircle(ORB_CX, ORB_CY, (int)r3, c3);

    // 第3层填充（极淡）
    {
        uint16_t tmp = tft.readPixel(ORB_CX, ORB_CY);
        (void)tmp;
    }
    tft.drawCircle(ORB_CX, ORB_CY, (int)r3 - 1,
                   rec_blink ? 0x1800 : 0x0014);

    // ── 第2层光环 ─────────────────────────────────────────
    float r2 = ORB_R_MAX + 2.0f + sinf(t * 1.8f + 1.0f) * 5.0f + audio_boost * 12.0f;
    uint16_t c2 = rec_blink ? (blink_half ? C_REC : 0x8800) : C_ORB_RING2;
    drawOrbCircle(ORB_CX, ORB_CY, (int)r2, c2);

    // ── 第1层光环 ─────────────────────────────────────────
    float r1 = ORB_R_MAX - 4.0f + sinf(t * 2.5f + 2.0f) * 4.0f + audio_boost * 8.0f;
    uint16_t c1 = rec_blink ? C_REC : C_ORB_RING1;
    drawOrbCircle(ORB_CX, ORB_CY, (int)r1, c1);

    // ── 核心光晕（3层渐变）─────────────────────────────────
    // 最外层淡晕
    int core_r_outer = ORB_R_MAX - 6 + (int)(audio_boost * 6.0f + idle_pulse * 8.0f);
    tft.drawCircle(ORB_CX, ORB_CY, core_r_outer, C_ORB_GLOW);

    // 中层
    int core_r_mid = ORB_R_MAX - 14 + (int)(audio_boost * 5.0f + idle_pulse * 6.0f);
    tft.fillCircle(ORB_CX, ORB_CY, core_r_mid, C_ORB_GLOW);

    // 内核（最亮）
    int core_r = ORB_R_MIN + (int)(audio_boost * 10.0f + idle_pulse * 10.0f);
    if (core_r > ORB_R_MAX - 10) core_r = ORB_R_MAX - 10;
    tft.fillCircle(ORB_CX, ORB_CY, core_r, C_ORB_CORE);

    // 核心高光点
    tft.fillCircle(ORB_CX - core_r / 3, ORB_CY - core_r / 3,
                   core_r / 3, C_WHITE);

    // 录音时在核心上方加一个红点
    if (recState == RECORDING && blink_half) {
        tft.fillCircle(ORB_CX, ORB_CY, core_r - 2, C_REC);
    }
}

// ════════════════════════════════════════════════════════════
//  ── 两侧迷你波形 ─────────────────────────────────────────
//
//  左右各 8 根波形柱，包裹着光球
// ════════════════════════════════════════════════════════════
void drawMiniWaves() {
    // 左侧波形（x 从 10 到 68）
    int lx = 10;
    for (int i = 0; i < MINI_WAVE_BARS; i++) {
        int idx = (wave_head - 1 - i + MINI_WAVE_BARS) % MINI_WAVE_BARS;
        float h = wave_heights[idx];
        int bar_h = 3 + (int)(h * MINI_WAVE_H);
        if (bar_h > MINI_WAVE_H) bar_h = MINI_WAVE_H;

        int bx = lx + i * (MINI_WAVE_W + MINI_WAVE_GAP);
        int by = ORB_CY - bar_h / 2;

        uint16_t col = (recState == RECORDING) ? C_WAVE : C_DIM;
        tft.fillRoundRect(bx, by, MINI_WAVE_W, bar_h, 1, col);
    }

    // 右侧波形（x 从 172 到 230）
    int rx = 172;
    for (int i = 0; i < MINI_WAVE_BARS; i++) {
        int idx = (wave_head - 1 - i + MINI_WAVE_BARS) % MINI_WAVE_BARS;
        float h = wave_heights[idx];
        int bar_h = 3 + (int)(h * MINI_WAVE_H);
        if (bar_h > MINI_WAVE_H) bar_h = MINI_WAVE_H;

        int bx = rx + i * (MINI_WAVE_W + MINI_WAVE_GAP);
        int by = ORB_CY - bar_h / 2;

        uint16_t col = (recState == RECORDING) ? C_WAVE : C_DIM;
        tft.fillRoundRect(bx, by, MINI_WAVE_W, bar_h, 1, col);
    }
}

// ════════════════════════════════════════════════════════════
//  ── 顶部状态行（时间 + 日期）───────────────────────────────
void drawTopBar() {
    struct tm t;
    bool validTime = getLocalTime(&t);

    // 日期
    if (validTime) {
        const char* weekdays[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
        char date_buf[24];
        sprintf(date_buf, "%04d-%02d-%02d  %s",
                t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                weekdays[t.tm_wday]);
        tft.setTextDatum(TC_DATUM);
        tft.setTextColor(C_TEXT, C_BG);
        tft.setTextFont(1);
        tft.drawString(date_buf, 120, 8);
    }

    // 时间（大字）
    if (validTime) {
        char time_buf[12];
        sprintf(time_buf, "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(C_GOLD, C_BG);
        tft.setTextFont(4);
        tft.drawString(time_buf, 120, 38);
    }
}

// ════════════════════════════════════════════════════════════
//  ── 底部状态行 ────────────────────────────────────────────
void drawBottomBar() {
    int y_base = 235;

    // REC 状态 + 时长
    if (recState == RECORDING) {
        unsigned long elapsed = (millis() - recStartMs) / 1000;
        int h = elapsed / 3600;
        int m = (elapsed % 3600) / 60;
        int s = elapsed % 60;

        char buf[20];
        if (h > 0)
            sprintf(buf, "%02d:%02d:%02d", h, m, s);
        else
            sprintf(buf, "%02d:%02d", m, s);

        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(C_REC, C_BG);
        tft.setTextFont(4);
        tft.drawString(buf, 120, y_base + 8);

        // 文件大小
        float mb = (float)totalUploadBytes / (1024.0f * 1024.0f);
        char mb_buf[16];
        sprintf(mb_buf, "%.2f MB", mb);
        tft.setTextFont(1);
        tft.setTextColor(C_TEXT, C_BG);
        tft.drawString(mb_buf, 120, y_base + 32);
    } else {
        tft.setTextDatum(MC_DATUM);
        tft.setTextFont(2);
        tft.setTextColor(C_DIM, C_BG);
        tft.drawString("STANDBY", 120, y_base + 8);
        tft.setTextFont(1);
        tft.drawString("Press BOOT to record", 120, y_base + 32);
    }

    // WiFi 状态（底部左右角）
    tft.setTextFont(1);
    if (WiFi.status() == WL_CONNECTED) {
        char ip_buf[24];
        sprintf(ip_buf, "IP:%s", WiFi.localIP().toString().c_str());
        tft.setTextDatum(TL_DATUM);
        tft.setTextColor(C_DIM, C_BG);
        tft.drawString(ip_buf, 5, 308);

        char rssi_buf[12];
        sprintf(rssi_buf, "%ddBm", rssi);
        tft.setTextDatum(TR_DATUM);
        uint16_t rssi_col = (rssi > -60) ? C_WAVE : (rssi > -75) ? C_GOLD : C_WARN;
        tft.setTextColor(rssi_col, C_BG);
        tft.drawString(rssi_buf, 235, 308);
    } else {
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(C_WARN, C_BG);
        tft.drawString("WIFI OFFLINE", 120, 308);
    }
}

// ════════════════════════════════════════════════════════════
//  ── 完整 UI ───────────────────────────────────────────────
void drawFullUI() {
    if (firstDraw) {
        tft.fillScreen(C_BG);
        firstDraw = false;
    }

    drawTopBar();       // 顶部：日期 + 时间
    drawMiniWaves();    // 两侧：迷你波形
    drawGeminiOrb();    // 中央：光球（核心动画）
    drawBottomBar();    // 底部：录音状态 + WiFi
}

// ════════════════════════════════════════════════════════════
//  ── 录音控制 ──────────────────────────────────────────────
void startRecording() {
    tft.fillScreen(C_BG);
    tft.setTextDatum(MC_DATUM);
    tft.setTextFont(2);
    tft.setTextColor(C_GOLD, C_BG);
    tft.drawString("Connecting to server...", 120, 150);
    delay(200);

    String resp = sendCmd("start");
    Serial.print("[REC] start: "); Serial.println(resp);
    if (resp.startsWith("ERROR") || resp.startsWith("ERR")) {
        recState = ERROR;
        return;
    }
    recState = RECORDING;
    frameCount = 0;
    totalUploadBytes = 0;
    recStartMs = millis();
    firstDraw = true;  // 强制重绘
    Serial.println("[REC] Started");
}

void stopRecording() {
    Serial.println("[REC] Stopping...");
    recState = IDLE;
    sendCmd("stop");
    unsigned long sec = (millis() - recStartMs) / 1000;
    Serial.printf("[REC] Done: %u frames, %u bytes, %lu sec\n",
                  frameCount, totalUploadBytes, sec);
    firstDraw = true;
}

// ════════════════════════════════════════════════════════════
//  ── setup / loop ──────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n====== ESP32 Voice Recorder ======");

    pinMode(BTN_REC_GPIO, INPUT_PULLUP);

    // 屏幕
    tft.init();
    tft.setRotation(0);
    tft.fillScreen(C_BG);
    Serial.println("[TFT] ready");

    // 初始化波形缓冲
    for (int i = 0; i < MINI_WAVE_BARS; i++) wave_heights[i] = 0.0f;

    // 连接提示
    tft.setTextDatum(MC_DATUM);
    tft.setTextFont(2);
    tft.setTextColor(C_GOLD, C_BG);
    tft.drawString("WiFi connecting...", 120, 130);
    tft.setTextColor(C_TEXT, C_BG);
    tft.setTextFont(1);
    tft.drawString(ssid, 120, 155);

    // WiFi
    WiFi.begin(ssid, password);
    int wc = 0;
    while (WiFi.status() != WL_CONNECTED) {
        delay(300);
        wc++;
        Serial.printf("[WIFI] %d\n", wc);
        if (wc > 60) ESP.restart();
    }
    Serial.print("[WIFI] "); Serial.println(WiFi.localIP());

    startNTP();
    initI2SMic();

    // 清空 DMA 缓冲区
    size_t dummy = 0;
    i2s_read(I2S_PORT, mic_buf, sizeof(mic_buf), &dummy, 100);

    Serial.println("[READY]");
}

void loop() {
    pollNTP();
    checkWiFi();

    if (wasButtonPressed()) {
        if (recState == IDLE) startRecording();
        else if (recState == RECORDING) stopRecording();
    }

    // 录音时采集并上传
    if (recState == RECORDING) {
        size_t flen = readMicFrame(pcm_frame_buf, sizeof(pcm_frame_buf));
        if (flen > 0 && uploadFrame(pcm_frame_buf, flen)) {
            frameCount++;
            totalUploadBytes += flen;
        }
    }

    // 每帧都更新 UI（光球动画需要流畅）
    drawFullUI();

    // 错误处理
    if (recState == ERROR) {
        tft.fillScreen(C_BG);
        tft.setTextDatum(MC_DATUM);
        tft.setTextFont(2);
        tft.setTextColor(C_WARN, C_BG);
        tft.drawString("SERVER ERROR", 120, 130);
        tft.drawString("Check server IP", 120, 155);
        delay(3000);
        recState = IDLE;
        firstDraw = true;
    }

    delay(10);   // ~100fps UI
}
