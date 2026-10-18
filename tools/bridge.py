"""将本机歌词 API 同步给 P4；整曲时间轴只在内容改变时发送。"""
import argparse
import hashlib
import json
import math
import time
import urllib.request
from wire_protocol import Decoder, encode


def numeric(value, low=0, high=86400000, default=0):
    result = float(value) if isinstance(value, (int, float)) else default
    return min(high, max(low, result)) if math.isfinite(result) else default


def compact_state(source):
    track = source.get("track") or {}
    lyrics = source.get("lyrics") or {}
    lines = []
    for line in lyrics.get("lines", []):
        words = []
        for word in line.get("words", []):
            start = numeric(word.get("start"))
            end = numeric(word.get("end", start + numeric(word.get("duration"))))
            words.append({"text": str(word.get("text", "")), "start": start, "end": max(start, end)})
        lines.append({"time_ms": numeric(line.get("time_ms")), "text": str(line.get("text", "")), "words": words})
    lines.sort(key=lambda line: line["time_ms"])
    if len(lines) > 2000 or sum(len(line["words"]) for line in lines) > 20000:
        raise ValueError("歌词时间轴过大，超出开发板限制")
    return {
        "schema_version": 1,
        "track": {
            "title": str(track.get("title", "")), "artist": str(track.get("artist", "")),
            "status": str(track.get("status", "stopped")),
            "position_ms": numeric(track.get("position_ms")), "duration_ms": numeric(track.get("duration_ms")),
            "rate": numeric(track.get("rate"), 0, 8, 1),
        },
        "lyrics": {"lines": lines, "plain": str(lyrics.get("plain", ""))[:4096]},
        "offset_ms": numeric(source.get("offset_ms"), -600000, 600000),
    }


def timeline_id(state):
    identity = [state["track"]["title"], state["track"]["artist"], state["lyrics"]]
    return hashlib.sha256(json.dumps(identity, ensure_ascii=False, sort_keys=True).encode("utf-8")).hexdigest()


class Link:
    def __init__(self, serial_port):
        self.port = serial_port
        self.decoder = Decoder()
        self.sequence = 0
        self.acknowledged_id = ""

    def exchange(self, message):
        self.sequence = self.sequence % 2147483647 + 1
        message = {**message, "v": 1, "seq": self.sequence}
        frame = encode(message)
        if self.port.write(frame) != len(frame):
            raise OSError("USB 串口未完整写入")
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            for reply in self.decoder.feed(self.port.read(512)):
                if isinstance(reply, dict) and reply.get("seq") == self.sequence and reply.get("service") == "LyricsP4":
                    if not reply.get("ok"):
                        self.acknowledged_id = ""
                        raise ValueError("开发板拒绝消息：" + str(reply.get("error")))
                    return reply
        self.acknowledged_id = ""
        raise TimeoutError("开发板未确认消息，请确认已烧入歌词固件且端口正确")

    def sync(self, state):
        identity = timeline_id(state)
        if identity != self.acknowledged_id:
            reply = self.exchange({"type": "timeline", "id": identity, "state": state})
            self.acknowledged_id = identity
        else:
            # 进度帧不重复携带整曲歌词，暂停和拖动仍按绝对位置同步。
            reply = self.exchange({"type": "sync", "id": identity, "state": {key: value for key, value in state.items() if key != "lyrics"}})
        return reply


def get_source(url):
    with urllib.request.urlopen(url.rstrip("/") + "/api/state", timeout=2) as response:
        if response.status != 200:
            raise OSError("本机歌词 API 返回错误")
        payload = response.read(2 * 1024 * 1024 + 1)
        if len(payload) > 2 * 1024 * 1024:
            raise ValueError("本机歌词 API 响应过大")
        source = json.loads(payload)
        if source.get("schema_version") != 1:
            raise ValueError("本机歌词 API 版本不兼容")
        return source


def get_state(url):
    return compact_state(get_source(url))


def main():
    import serial
    from serial.tools import list_ports
    parser = argparse.ArgumentParser(description="P4 USB 歌词同步")
    parser.add_argument("--port", help="板载 USB Serial/JTAG 对应 COM 端口")
    parser.add_argument("--api", default="http://127.0.0.1:8765")
    parser.add_argument("--list", action="store_true", help="列出串口后退出")
    parser.add_argument("--once", action="store_true", help="同步一次后退出")
    args = parser.parse_args()
    ports = list(list_ports.comports())
    if args.list:
        for port in ports:
            print(f"{port.device}: {port.description}  VID={port.vid!s} PID={port.pid!s}")
        return
    if not args.port:
        candidates = [port.device for port in ports if port.vid == 0x303A and port.pid == 0x1001]
        if len(candidates) != 1:
            raise SystemExit("无法唯一确定板载 USB 串口，请使用 --list 查看，再通过 --port COM号 指定")
        args.port = candidates[0]
    while True:
        try:
            # 显式保持 DTR/RTS 为低，避免通过桥接器复位开发板。
            port = serial.Serial(port=None, baudrate=115200, timeout=0.05, write_timeout=3)
            port.dtr = False
            port.rts = False
            port.port = args.port
            with port:
                link = Link(port)
                hello = link.exchange({"type": "hello"})
                if not hello.get("fonts_ready"):
                    raise ValueError("开发板字体未就绪，请检查 SD 卡 fonts 目录并重启")
                print(f"已连接 {args.port}，正在同步 QQ 音乐歌词", flush=True)
                while True:
                    started = time.monotonic()
                    link.sync(get_state(args.api))
                    if args.once:
                        return
                    time.sleep(max(0, 0.2 - (time.monotonic() - started)))
        except (OSError, ValueError, TimeoutError) as error:
            if args.once:
                raise SystemExit(str(error))
            print(f"等待重新连接：{error}", flush=True)
            time.sleep(1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
