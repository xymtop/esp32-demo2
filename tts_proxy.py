"""ESP32 TTS 中转服务器
Baidu TTS (HTTPS) -> HTTP 流式 MP3 给 ESP32（避免 ESP32 证书问题）

运行方法:
uv run --with flask --with requests python tts_proxy.py

接口:
  GET /tts?text=你好
  GET /beep?freq=440&duration=500
"""

from flask import Flask, request, Response
import requests
from datetime import datetime
import logging

LOG_FILE = "proxy.log"
logging.basicConfig(
    level=logging.INFO,
    format="%(message)s",
    handlers=[
        logging.FileHandler(LOG_FILE, encoding="utf-8"),
        logging.StreamHandler(),
    ],
)
log = logging.getLogger("tts_proxy")


def log_req(msg):
    ts = datetime.now().strftime("%H:%M:%S")
    log.info(f"[{ts}] {msg}")

app = Flask(__name__)

BAIDU_TTS_URL = "https://fanyi.baidu.com/gettts"


@app.route("/tts")
def tts():
    """流式转发百度 TTS 的 MP3 给 ESP32"""
    text = request.args.get("text", "你好")
    log_req(f">>> /tts  text={text}  from={request.remote_addr}")

    try:
        resp = requests.get(
            BAIDU_TTS_URL,
            params={"lan": "zh", "text": text, "spd": "5", "source": "web"},
            headers={
                "User-Agent": (
                    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                    "AppleWebKit/537.36 (KHTML, like Gecko) "
                    "Chrome/120.0.0.0 Safari/537.36"
                ),
                "Referer": "https://fanyi.baidu.com/",
            },
            timeout=10,
            stream=False,
        )
        if resp.status_code == 200:
            body = resp.content  # fully buffered since stream=False upstream
            cl = len(body)
            first4 = body[:4].hex()
            log_req(f"<<< /tts  200 OK, ct=audio/mpeg, len={cl}, head={first4}")
            log_req(f"<<< /tts  body-start={body[:8].hex()}")
            resp2 = Response(body)
            resp2.headers["Content-Type"] = "audio/mpeg"
            resp2.headers["Content-Length"] = str(cl)
            resp2.headers["Connection"] = "close"
            return resp2
        else:
            log_req(f"<<< /tts  status={resp.status_code}")
    except Exception as e:
        log_req(f"<<< /tts  ERROR: {e}")

    return "TTS error", 500


@app.route("/beep")
def beep():
    """正弦波 WAV 测试音"""
    import struct, math, io, wave

    freq = int(request.args.get("freq", 440))
    duration = int(request.args.get("duration", 500))
    sample_rate = 16000
    n = int(sample_rate * duration / 1000)

    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sample_rate)
        for i in range(n):
            val = int(math.sin(2 * math.pi * freq * i / sample_rate) * 8000)
            w.writeframes(struct.pack("<h", val))

            body = buf.getvalue()
    log_req(f"<<< /beep  200, freq={freq}, dur={duration}, rate={sample_rate}, len={len(body)}")
    resp = Response(body, mimetype="audio/wav")
    resp.headers["Content-Length"] = str(len(body))
    resp.headers["Connection"] = "close"
    return resp


if __name__ == "__main__":
    print("=" * 50)
    print("ESP32 TTS Proxy Server")
    print("=" * 50)
    print("Endpoints:")
    print("  /tts?text=你好   (Baidu TTS)")
    print("  /beep?freq=440&duration=500 (sine wave)")
    print("=" * 50)
    app.run(host="0.0.0.0", port=5000, debug=True)
