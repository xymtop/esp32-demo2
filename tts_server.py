"""ESP32 TTS 中转服务器
百度TTS -> 流式MP3给ESP32（省内存）

运行方法:
uv run --with flask --with requests python tts_server.py
"""

from flask import Flask, request, Response
import requests

app = Flask(__name__)

BAIDU_TTS_URL = "https://fanyi.baidu.com/gettts"

@app.route('/tts')
def tts():
    """流式转发百度TTS的MP3给ESP32"""
    text = request.args.get('text', '你好')
    print(f"TTS: ---------{text}")

    try:
        resp = requests.get(
            BAIDU_TTS_URL,
            params={'lan': 'zh', 'text': text, 'spd': '5', 'source': 'web'},
            headers={
                'User-Agent': 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36',
                'Referer': 'https://fanyi.baidu.com/',
            },
            timeout=10,
            stream=True
        )
        if resp.status_code == 200:
            return Response(
                resp.iter_content(chunk_size=1024),
                mimetype='audio/mpeg'
            )
    except Exception as e:
        print(f"TTS error: {e}")

    return "TTS error", 500


@app.route('/beep')
def beep():
    """正弦波WAV测试音"""
    import struct, math
    freq = int(request.args.get('freq', 440))
    duration = int(request.args.get('duration', 500))
    sample_rate = 16000
    n = int(sample_rate * duration / 1000)
    samples = bytearray()
    for i in range(n):
        val = int(math.sin(2 * math.pi * freq * i / sample_rate) * 8000)
        samples.extend(struct.pack('<h', val))

    wav = bytearray()
    wav += b'RIFF'
    wav += struct.pack('<I', 36 + len(samples))
    wav += b'WAVE'
    wav += b'fmt '
    wav += struct.pack('<I', 16)
    wav += struct.pack('<H', 1)
    wav += struct.pack('<H', 1)
    wav += struct.pack('<I', sample_rate)
    wav += struct.pack('<I', sample_rate * 2)
    wav += struct.pack('<H', 2)
    wav += struct.pack('<H', 16)
    wav += b'data'
    wav += struct.pack('<I', len(samples))
    wav += samples

    return Response(bytes(wav), mimetype='audio/wav')


if __name__ == '__main__':
    print("=" * 50)
    print("ESP32 TTS Server (Baidu TTS streaming)")
    print("=" * 50)
    print("Endpoints: /tts?text=你好  |  /beep")
    print("=" * 50)
    app.run(host='0.0.0.0', port=5000, debug=True)
