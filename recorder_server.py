"""ESP32 录音笔服务器
接收 ESP32 通过 HTTP POST 发送的 PCM 音频流，按小时分片写入 WAV 文件。

运行方法:
    uv run --with flask --with gunicorn python recorder_server.py

接口:
    POST /record        — 上传 PCM 音频数据（每帧 ~1600ms，8kHz/16bit/Mono）
    GET  /record?cmd=start  — 开启新录音段
    GET  /record?cmd=stop   — 停止录音
    GET  /record?cmd=status  — 返回录音状态
    GET  /download/<hour_file> — 下载指定小时的文件（如 2026-05-16_14.wav）
    GET  /recordings          — 返回所有已保存的录音文件列表
"""

from flask import Flask, request, Response, jsonify, send_file
import struct, wave, io, os, threading, time, logging
from datetime import datetime, timedelta
from pathlib import Path

# ── 日志配置 ────────────────────────────────────────────────
LOG_FILE = "recorder.log"
logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
    handlers=[
        logging.FileHandler(LOG_FILE, encoding="utf-8"),
        logging.StreamHandler(),
    ],
)
log = logging.getLogger("recorder")

# ── 配置 ────────────────────────────────────────────────────
RECORDINGS_DIR = Path("recordings")
RECORDINGS_DIR.mkdir(exist_ok=True)

SAMPLE_RATE = 8000       # Hz（与 ESP32 端匹配）
SAMPLE_WIDTH = 2         # 16-bit = 2 bytes
CHANNELS = 1             # Mono

# 每帧字节数（与 ESP32 端 MATCH_AUDIO_CHUNK_SIZE 必须一致）
# 2048 samples × 2 bytes = 4096 bytes/frame
CHUNK_BYTES = 4096

# 服务器监听地址（0.0.0.0 = 允许局域网访问）
SERVER_HOST = "0.0.0.0"
SERVER_PORT = 5001

# ── 状态管理 ────────────────────────────────────────────────
state = {
    "recording": False,
    "current_wav": None,       # 当前正在写入的 wave.Wave_write 对象
    "current_path": None,      # 当前文件路径
    "current_hour": None,      # 当前文件对应的小时字符串 "YYYY-MM-DD_HH"
    "file_lock": threading.Lock(),
    "total_frames": 0,         # 当前文件已写入帧数
    "session_start": None,    # 本次录音会话开始时间
    "total_bytes": 0,
    "start_time": None,
    "last_frame_time": None,
}

app = Flask(__name__)


def get_hour_path(hour_str=None) -> tuple:
    """返回指定小时的 .wav 文件路径（绝对路径），并确保目录存在。"""
    if hour_str is None:
        hour_str = datetime.now().strftime("%Y-%m-%d_%H")
    filename = f"{hour_str}.wav"
    path = RECORDINGS_DIR / filename
    return str(path), hour_str


def open_new_wav(hour_str=None) -> tuple:
    """新建 WAV 文件，返回 (wave_obj, file_obj, path)。"""
    path, hour = get_hour_path(hour_str)
    # 确保文件不存在（每小时只有一个文件）
    if not os.path.exists(path):
        log.info(f"[WAV] Creating new file: {path}")
    file_obj = open(path, "ab")   # append binary，避免覆盖
    wav_obj = wave.open(file_obj, "wb")
    wav_obj.setnchannels(CHANNELS)
    wav_obj.setsampwidth(SAMPLE_WIDTH)
    wav_obj.setframerate(SAMPLE_RATE)
    return wav_obj, file_obj, path


def ensure_current_wav():
    """检查是否需要切换到新小时的 WAV 文件。"""
    current_hour = datetime.now().strftime("%Y-%m-%d_%H")
    with state["file_lock"]:
        if state["current_hour"] != current_hour:
            log.info(f"[WAV] Hour changed: {state['current_hour']} -> {current_hour}, rolling new file")
            if state["current_wav"] is not None:
                try:
                    state["current_wav"].close()
                except Exception:
                    pass
            state["current_wav"], _, state["current_path"] = open_new_wav(current_hour)
            state["current_hour"] = current_hour
            state["total_frames"] = 0
            state["total_bytes"] = 0


def write_audio_chunk(pcm_data: bytes):
    """线程安全地向当前 WAV 文件写入一帧 PCM 数据。"""
    if len(pcm_data) != CHUNK_BYTES:
        log.warning(f"[AUDIO] Unexpected chunk size: {len(pcm_data)} (expected {CHUNK_BYTES})")
    with state["file_lock"]:
        if state["current_wav"] is None:
            return
        try:
            state["current_wav"].writeframes(pcm_data)
            state["total_frames"] += 1
            state["total_bytes"] += len(pcm_data)
        except Exception as e:
            log.error(f"[AUDIO] Write error: {e}")


def finalize_wav():
    """安全关闭当前 WAV 文件（不清空状态）。"""
    with state["file_lock"]:
        if state["current_wav"] is not None:
            try:
                state["current_wav"].close()
                log.info(f"[WAV] File finalized: {state['current_path']} "
                         f"({state['total_frames']} frames, {state['total_bytes']} bytes)")
            except Exception as e:
                log.error(f"[WAV] Finalize error: {e}")
            state["current_wav"] = None


# ── Flask 路由 ──────────────────────────────────────────────

@app.route("/record", methods=["GET", "POST"])
def record():
    """录音控制 + 数据上传。"""
    # GET: 控制命令
    if request.method == "GET":
        cmd = request.args.get("cmd", "")
        if cmd == "start":
            ensure_current_wav()
            with state["file_lock"]:
                state["recording"] = True
                state["session_start"] = datetime.now().isoformat()
                state["last_frame_time"] = time.time()
            log.info("[REC] Recording started")
            return jsonify({"status": "recording", "started_at": state["session_start"]})

        elif cmd == "stop":
            with state["file_lock"]:
                state["recording"] = False
            log.info("[REC] Recording stopped")
            return jsonify({"status": "stopped", "last_file": state["current_path"]})

        elif cmd == "status":
            with state["file_lock"]:
                duration_sec = state["total_bytes"] // (SAMPLE_RATE * SAMPLE_WIDTH * CHANNELS)
            return jsonify({
                "recording": state["recording"],
                "current_file": state["current_path"],
                "total_frames": state["total_frames"],
                "duration_sec": duration_sec,
                "session_start": state["session_start"],
            })

        elif cmd == "reset":
            finalize_wav()
            with state["file_lock"]:
                state["recording"] = False
                state["current_wav"] = None
                state["current_path"] = None
                state["current_hour"] = None
                state["total_frames"] = 0
                state["total_bytes"] = 0
            log.info("[REC] State reset")
            return jsonify({"status": "reset"})

        else:
            return jsonify({"msg": "Use ?cmd=start|stop|status|reset"})

    # POST: 接收音频数据
    if not state["recording"]:
        return Response("NOT RECORDING", status=400)

    data = request.data
    if len(data) == 0:
        return Response("EMPTY DATA", status=400)

    # 更新最后帧时间
    with state["file_lock"]:
        state["last_frame_time"] = time.time()

    # 检查是否需要切换小时文件
    ensure_current_wav()

    # 写入音频数据
    write_audio_chunk(data)

    return Response("OK", status=200)


@app.route("/recordings", methods=["GET"])
def list_recordings():
    """返回所有已保存的录音文件列表。"""
    files = sorted(RECORDINGS_DIR.glob("*.wav"), key=lambda p: p.stat().st_mtime, reverse=True)
    result = []
    for f in files:
        size = f.stat().st_size
        # 估算时长（字节 / 每秒字节数）
        duration_sec = size / (SAMPLE_RATE * SAMPLE_WIDTH * CHANNELS)
        result.append({
            "filename": f.name,
            "size_bytes": size,
            "duration_sec": round(duration_sec, 1),
        })
    return jsonify({"files": result, "count": len(result)})


@app.route("/download/<path:filename>", methods=["GET"])
def download(filename):
    """下载指定小时录音文件。"""
    safe_name = os.path.basename(filename)   # 防止路径穿越
    path = RECORDINGS_DIR / safe_name
    if not path.exists():
        return jsonify({"error": "File not found"}), 404
    return send_file(path, mimetype="audio/wav", as_attachment=True,
                     download_name=safe_name)


# ── 启动 ────────────────────────────────────────────────────

if __name__ == "__main__":
    print("=" * 56)
    print("  ESP32 录音笔服务器")
    print("=" * 56)
    print(f"  录音保存目录: {RECORDINGS_DIR.resolve()}")
    print(f"  采样率:       {SAMPLE_RATE} Hz / {SAMPLE_WIDTH*8}-bit / Mono")
    print(f"  每帧大小:     {CHUNK_BYTES} bytes")
    print(f"  每小时自动分片: YES")
    print("=" * 56)
    print("  接口说明:")
    print("    GET  /record?cmd=start       开启录音")
    print("    POST /record                上传音频帧")
    print("    GET  /record?cmd=stop        停止录音")
    print("    GET  /record?cmd=status     录音状态")
    print("    GET  /recordings             文件列表")
    print("    GET  /download/<file>        下载录音")
    print("=" * 56)
    app.run(host=SERVER_HOST, port=SERVER_PORT, debug=False, threaded=True)
