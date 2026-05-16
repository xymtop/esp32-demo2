# ESP32 TTS 播放器

基于 [ESP32-audioI2S](https://github.com/pschatzmann/arduino-audio-driver) 库，通过百度 TTS 在线接口播放语音。

---

## 依赖

Arduino Library Manager 搜索安装：**ESP32-audioI2S**（作者 ps 关键字）

---

## 代码

```cpp
#include <Arduino.h>
#include <WiFi.h>
#include <Audio.h>

const char* ssid = "YOUR_WIFI";
const char* pass = "YOUR_PASS";

Audio audio;

void setup() {
    Serial.begin(115200);
    WiFi.begin(ssid, pass);
    while (WiFi.status() != WL_CONNECTED) delay(500);

    // BCLK=GPIO26, LRC=GPIO25, DIN=GPIO22（根据实际接线，见下方接线表）
    audio.setPinout(26, 25, 22);
    audio.setVolume(80);

    // 百度 TTS 在线接口
    const char* tts_url =
        "https://fanyi.baidu.com/gettts?lan=zh"
        "&text=%E5%A1%AB%E5%85%A5%E4%BD%A0%E7%9A%84%E6%96%87%E6%9C%AC"
        "&spd=5&source=web";
    audio.connecttohost(tts_url);
}

void loop() {
    audio.loop();
    delay(10);
}
```

---

## 接线

| ESP32      | MAX98357 功放 |
|-----------|--------------|
| GPIO26    | BCLK         |
| GPIO25    | LRC          |
| GPIO22    | DIN          |
| 3.3V      | VIN          |
| GND       | GND          |
| 3.3V      | SD/EN（必须接，否则静音） |

> MAX98357 的 GAIN 引脚悬空即可，SPKR+/SPKR- 接扬声器（4~8Ω）。

---

## 百度 TTS 接口说明

**接口地址：**

```
https://fanyi.baidu.com/gettts?lan=zh&text=文本内容&spd=5&source=web
```

**参数说明：**

| 参数  | 说明                                      |
|-------|------------------------------------------|
| `lan` | 语言，固定为 `zh`（中文）                  |
| `text`| URL 编码后的中文文本                      |
| `spd` | 语速，范围 1~9，数值越大语速越快           |
| `source` | 来源，固定为 `web`                      |

**示例：将中文转为 URL 编码**

```cpp
#include <URLEncoder.h>  // 或使用手动编码

// 百度 TTS 不需要签名，可直接拼接 URL
// "你好世界" -> text=%E4%BD%A0%E5%A5%BD%E4%B8%96%E7%95%8C
```

---

## 使用

1. 安装 `ESP32-audioI2S` 库
2. 填入 WiFi 账号密码
3. 确认 `audio.setPinout(26, 25, 22)` 与实际接线一致
4. 修改 `text=` 参数中的中文内容（记得 URL 编码），或用 `WiFiClient` 调用百度 TTS 接口
