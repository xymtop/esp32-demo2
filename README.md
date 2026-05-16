# ESP32 Audio Demo

## 库安装
在 Arduino Library Manager 搜索安装：
- TFT_eSPI (by Bodmer)
- ESP32-audioI2S (by ps关键字)

## 配置 TFT_eSPI
编辑 `C:\Users\xymto\Documents\Arduino\libraries\TFT_eSPI\User_Setups\Setup24_ST7789.h`，或直接在代码开头定义引脚。

## 接线图

### 麦克风（I2S 数字麦克风）
| 麦克风 | ESP32 |
|--------|-------|
| VDD | 3.3V |
| GND | GND |
| SCK | GPIO32 |
| WS | GPIO33 |
| SD | GPIO34 |
| UR/L/R | GND |

### MAX98357 功放
| MAX98357 | ESP32 |
|----------|-------|
| VIN | 3.3V |
| GND | GND |
| BCLK | GPIO26 |
| LRC | GPIO25 |
| DIN | GPIO22 |
| SD/EN | 3.3V（必须接，否则静音）|
| GAIN | 悬空 |

### TFT 屏幕（ST7789 240x320）
| 屏幕 | ESP32 |
|------|-------|
| VCC | 3.3V |
| GND | GND |
| SDA/MOSI | GPIO23 |
| SCL/SCLK | GPIO18 |
| CS | GPIO5 |
| DC | GPIO19 |
| RST | GPIO21 |
| BL | 3.3V |

## 屏幕用法

屏幕使用 `TFT_eSPI` 库，通过 `tft` 对象操作（已在代码中初始化）。

### 初始化

```cpp
#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();

void setup() {
  tft.init();          // 初始化屏幕
  tft.setRotation(0);  // 设置旋转方向（0-3）
  tft.fillScreen(TFT_BLACK);  // 清屏
}
```

### 常用绘图方法

| 方法 | 说明 |
|------|------|
| `fillScreen(color)` | 用指定颜色填充全屏 |
| `setTextColor(fg, bg)` | 设置文字前景色和背景色 |
| `setTextFont(num)` | 设置字体（1=GFXFF，2=FreeMono，4=DejaVu） |
| `setTextDatum(datum)` | 设置文字对齐基准（`MC_DATUM`=居中） |
| `drawString(str, x, y)` | 在 `(x,y)` 处绘制字符串 |
| `fillCircle(x, y, r, color)` | 绘制填充圆 |
| `fillRect(x, y, w, h, color)` | 绘制填充矩形 |
| `fillRoundRect(x, y, w, h, r, color)` | 绘制圆角矩形 |

### 颜色示例

```cpp
#define C_BG       0x0820  // 深空蓝（背景）
#define C_GOLD     0xFEA0  // 金色（高亮文字）
#define C_VISOR    0x04FF  // 玻璃蓝
#define TFT_BLACK  0x0000
#define TFT_WHITE  0xFFFF
```

### 完整示例

```cpp
// 在屏幕中央显示 "Hello"
tft.fillScreen(TFT_BLACK);
tft.setTextDatum(MC_DATUM);         // 居中对齐
tft.setTextColor(TFT_GREEN, TFT_BLACK);
tft.setTextFont(4);                // 较大字体
tft.drawString("Hello!", 120, 100);

// 画一个圆
tft.fillCircle(60, 60, 30, TFT_RED);

// 带圆角的提示框
tft.fillRoundRect(10, 200, 220, 30, 10, 0x0820);
tft.setTextColor(TFT_WHITE, 0x0820);
tft.setTextFont(2);
tft.drawString("Press button to start", 120, 215);
```

---

## 喇叭用法

喇叭（MAX98357 I2S 功放）配合 `ESP32-audioI2S` 库使用，播放 TTS 语音或测试音。

### 初始化

```cpp
#include <Audio.h>

Audio audio;
const char* tts_host = "192.168.1.100";  // 替换为运行 tts_server.py 的电脑 IP
const int   tts_port = 5000;

// 在 setup() 中配置 I2S 引脚
void setup() {
  // WiFi 连接后...
  audio.setPinout(26, 25, 22);  // BCLK=26, LRC=25, DIN=22
  audio.setVolume(80);           // 音量 0-100
}
```

### 播放 TTS 语音

通过 HTTP 请求从 Python TTS 服务器获取流式 MP3 并播放：

```cpp
// 让太空人说一句话
void speak(const char* text) {
  char url[256];
  sprintf(url, "http://%s:%d/tts?text=%s", tts_host, tts_port, text);
  audio.connecttohost(url);
}

// 在 loop() 或事件中调用
speak("你好，欢迎使用 ESP32 语音系统");
```

### 播放提示音 / 蜂鸣

通过 `/beep` 端点播放正弦波 WAV：

```cpp
// 播放 440Hz 提示音，持续 500ms
void beep(int freq = 440, int duration = 500) {
  char url[128];
  sprintf(url, "http://%s:%d/beep?freq=%d&duration=%d",
          tts_host, tts_port, freq, duration);
  audio.connecttohost(url);
}

// 用法示例
beep(880, 300);    // 高音 "滴"
beep(440, 200);    // 标准音
beep(262, 500);    // C4 中音
```

### audio 库事件回调（可选）

```cpp
void loop() {
  audio.loop();
}

// TTS 播放完成回调
void audio_eof_speech(const char *info) {
  Serial.println("语音播放完毕");
}

// 播放错误回调
void audio_error(const char *info) {
  Serial.print("Audio Error: ");
  Serial.println(info);
}
```

### 常用 audio 方法

| 方法 | 说明 |
|------|------|
| `audio.connecttohost(url)` | 播放网络音频（MP3/WAV） |
| `audio.stopSong()` | 停止播放 |
| `audio.pauseResume()` | 暂停/继续 |
| `audio.setVolume(v)` | 设置音量（0-100） |
| `audio.isRunning()` | 当前是否正在播放 |

---

---

## 录音笔

将 ESP32 + I2S 麦克风变成网络录音笔，录音按小时自动分片保存在电脑端。

### 接线

与上面的麦克风接线完全相同（复用同一个 I2S 麦克风）：

| 麦克风 | ESP32 |
|--------|-------|
| VDD | 3.3V |
| GND | GND |
| SCK | GPIO32 |
| WS | GPIO33 |
| SD | GPIO34 |
| UR/L/R | GND |

### Python 服务器

```bash
uv run --with flask python recorder_server.py
```

服务器运行后监听 `http://0.0.0.0:5001`，录音文件保存在 `recordings/` 目录，每小时一个 `.wav` 文件。

### ESP32 固件

在 Arduino IDE 中打开 `recorder.ino`，修改顶部的 `rec_host` 为运行 `recorder_server.py` 的电脑 IP：

```cpp
const char* rec_host = "192.168.137.1";  // 改为电脑 IP
const int   rec_port = 5001;
```

然后上传到 ESP32。

### 使用方法

1. 启动 `recorder_server.py`
2. 上传 `recorder.ino` 到 ESP32
3. 按一下 ESP32 的 **BOOT 按键（GPIO0）** 开始录音
4. 屏幕显示红色闪烁圆点表示正在录音
5. 再次按 BOOT 按键停止录音
6. 录音结束后，WAV 文件自动保存在 `recordings/` 目录，文件名格式：`YYYY-MM-DD_HH.wav`

### 接口说明

| 接口 | 说明 |
|------|------|
| `GET /record?cmd=start` | 开启录音 |
| `POST /record` | 上传音频帧（自动追加到当前小时文件） |
| `GET /record?cmd=stop` | 停止录音 |
| `GET /recordings` | 列出所有录音文件 |
| `GET /download/<file>` | 下载指定录音文件 |

### 音频参数

| 参数 | 值 |
|------|----|
| 采样率 | 8000 Hz |
| 位深 | 16-bit |
| 声道 | Mono |
| 每帧大小 | 4096 bytes（约 512ms 音频）|

---

## 运行

1. 启动 Python TTS 服务器：`uv run --with flask --with requests python tts_server.py`
2. 上传 ESP32 代码（记得修改代码中的 `tts_host` 为电脑 IP）
3. 打开浏览器访问 ESP32 的 IP 地址，屏幕将显示太空人时钟界面
