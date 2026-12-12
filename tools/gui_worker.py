"""界面外的媒体读取、WebSocket 同步和本次服务进程管理。"""
import shutil
import subprocess
import threading
import time
import json
import urllib.request

from websocket_transport import WebSocketPort, normalize_url
from bridge import Link, BoardBusy, compact_state, get_source
from run_host import healthy
from board_artwork import ArtworkCache
from lyrics_host.languages import project_lyrics, MODES
from lyrics_host.qq_cache import decode_lock



def sync_preview_settings(mode, offset):
    request = urllib.request.Request("http://127.0.0.1:8766/api/display",
        data=json.dumps({"mode": mode, "offset_ms": offset}).encode(),
        headers={"Content-Type": "application/json"}, method="POST")
    try:
        with urllib.request.urlopen(request, timeout=0.2) as response:
            return response.status == 202
    except (OSError, ValueError):
        return False


class BackendService:
    """Share the GUI process with the local media API; reuse an existing API if present."""

    def __init__(self):
        self.server = None

    def ensure(self, stopped):
        if self.server and self.thread.is_alive():
            return
        if stopped.is_set():
            raise InterruptedError()
        if healthy():
            return
        if not shutil.which("node"):
            raise RuntimeError("未找到 Node.js，无法读取 QQ 音乐缓存歌词")
        from lyrics_host.server import start_media
        self.close()
        self.server, self.stop = start_media(8765)
        self.thread = threading.Thread(target=self.server.serve_forever, args=(0.1,), daemon=True)
        self.thread.start()

    def close(self):
        if self.server:
            self.stop.set()
            self.server.shutdown()
            self.server.server_close()
            self.thread.join()
            self.server = None


class SyncLoop:
    def __init__(self):
        super().__init__()
        self.stopped = threading.Event()
        self.command_lock = threading.Lock()
        self.desired_url = ""
        self.offset_ms = 0
        self.language_mode = "original"
        self.last_status = None

    def set_offset_ms(self, value):
        with self.command_lock:
            self.offset_ms = max(-60000, min(60000, int(value)))

    def set_language_mode(self, mode):
        if mode not in MODES:
            raise ValueError("无效歌词语言模式")
        with self.command_lock:
            self.language_mode = mode

    def connect_url(self, port):
        with self.command_lock:
            self.desired_url = normalize_url(port) if port else ""

    def disconnect_device(self):
        self.connect_url("")

    def stop(self):
        self.stopped.set()

    def status(self, code, message):
        value = (code, message)
        if value != self.last_status:
            self.last_status = value
            self.connection_changed.emit(code, message)
            self.log_message.emit(message)

    def run(self):
        service = BackendService()
        artwork = ArtworkCache()
        port = None
        link = None
        opened_url = ""
        next_retry = 0
        previous_error = ""
        last_timeline = ""
        preview_settings = None
        next_preview = 0
        try:
            self.status("idle", "等待连接屏幕")
            while not self.stopped.is_set():
                started = time.monotonic()
                with self.command_lock:
                    requested = self.desired_url
                if requested != opened_url:
                    if port is not None:
                        port.close()
                    port = link = None
                    opened_url = ""
                    next_retry = 0
                try:
                    service.ensure(self.stopped)
                    source = get_source("http://127.0.0.1:8765")
                    with self.command_lock:
                        offset = self.offset_ms
                        language = self.language_mode
                    state = compact_state({**source, "lyrics": project_lyrics(source.get("lyrics") or {}, language)})
                    state["offset_ms"] = max(-600000, min(600000, state["offset_ms"] + offset))
                    preview_state = {**state, "lyrics": project_lyrics(source.get("lyrics") or {}, language)}
                    selection = (language, state["offset_ms"])
                    if selection != preview_settings or started >= next_preview:
                        sync_preview_settings(*selection)
                        preview_settings, next_preview = selection, started + 2
                    previous_error = ""
                except InterruptedError:
                    break
                except (OSError, ValueError, RuntimeError) as error:
                    message = f"媒体服务暂不可用：{error}"
                    self.status("service", "媒体服务暂不可用，正在重试")
                    if message != previous_error:
                        self.log_message.emit(message)
                        previous_error = message
                    self.snapshot.emit({"service_error": message})
                    if self.stopped.wait(1):
                        break
                    continue
                board = None
                latency = None
                if not requested:
                    self.status("idle", "等待连接屏幕")
                elif started >= next_retry:
                    try:
                        if port is None:
                            self.status("connecting", f"正在连接 {requested}")
                            port = WebSocketPort(requested)
                            port.open()
                            opened_url = requested
                            link = Link(port)
                            last_timeline = ""
                        sent = time.monotonic()
                        if not link.acknowledged_id:
                            board = link.exchange({"type": "hello"})
                        if board is not None and not board.get("fonts_ready"):
                            self.status("fonts", "屏幕字体未就绪，请拷贝字体并重启开发板")
                            next_retry = started + 1
                        else:
                            board = link.sync(state)
                            # Defer cover decoding while the voice or QRC worker is busy.
                            # Timeline updates above must never wait on this lock.
                            if link.artwork_capable and decode_lock.acquire(blocking=False):
                                try:
                                    cover = artwork.get(source, "http://127.0.0.1:8765")
                                finally:
                                    decode_lock.release()
                                art_reply = link.sync_artwork(cover)
                                if art_reply is not None:
                                    board = art_reply
                            latency = (time.monotonic() - sent) * 1000
                            self.status("connected", f"已连接 {requested} · 正在同步")
                            if last_timeline != link.acknowledged_id:
                                last_timeline = link.acknowledged_id
                                self.log_message.emit(f"屏幕已确认歌词时间轴：{len(state['lyrics']['lines'])} 行")
                    except BoardBusy:
                        # 已收到明确的忙响应，下一轮重试；无需关闭连接或重发已确认时间轴。
                        next_retry = time.monotonic() + 0.2
                    except (OSError, ValueError, TimeoutError) as error:
                        self.status("retry", f"连接中断，将自动重试：{error}")
                        if port is not None:
                            port.close()
                        port = link = None
                        opened_url = requested
                        next_retry = started + 1
                self.snapshot.emit({"source": source, "state": state, "preview_state": preview_state,
                                    "board": board, "latency": latency})
                self.stopped.wait(max(0.01, 0.2 - (time.monotonic() - started)))
        except Exception as error:
            self.status("error", f"同步已停止：{error}")
        finally:
            if port is not None:
                port.close()
            service.close()


class Event:
    """Small synchronous notification interface for the background service."""
    def __init__(self):
        self.handlers = []

    def connect(self, handler):
        self.handlers.append(handler)

    def emit(self, *args):
        for handler in self.handlers:
            handler(*args)


class SyncWorker(SyncLoop, threading.Thread):
    def __init__(self):
        super().__init__()
        self.daemon = True
        self.snapshot = Event()
        self.connection_changed = Event()
        self.log_message = Event()

    def wait(self, ms):
        self.join(ms / 1000)
        return not self.is_alive()
