"""界面外的媒体读取、串口同步和本次服务进程管理。"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time

from PySide6.QtCore import QThread, Signal
import serial
from serial.tools import list_ports
from bridge import Link, compact_state, get_source
from run_host import healthy

ROOT = Path(__file__).resolve().parents[1]


class BackendService:
    def __init__(self):
        self.process = None
        self.log = None

    def ensure(self, stopped):
        if healthy():
            return
        if not shutil.which("node"):
            raise RuntimeError("未找到 Node.js，无法读取 QQ 音乐缓存歌词")
        self.close()
        cache = ROOT / ".cache"
        cache.mkdir(exist_ok=True)
        self.log = (cache / "lyrics-host.log").open("ab")
        self.process = subprocess.Popen(
            [sys.executable, str(ROOT / "tools/lyrics_host/server.py")], cwd=ROOT,
            stdout=self.log, stderr=self.log,
            env={**os.environ, "PYTHONIOENCODING": "utf-8"},
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        deadline = time.monotonic() + 15
        while not healthy():
            if stopped.wait(0.15):
                raise InterruptedError()
            if self.process.poll() is not None or time.monotonic() > deadline:
                raise RuntimeError("媒体服务启动失败，请查看 .cache/lyrics-host.log")

    def close(self):
        if self.process is not None:
            if self.process.poll() is None:
                self.process.terminate()
                try:
                    self.process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.process.kill()
                    self.process.wait(timeout=2)
            self.process = None
        if self.log is not None:
            self.log.close()
            self.log = None


class SyncWorker(QThread):
    ports_changed = Signal(object)
    snapshot = Signal(object)
    connection_changed = Signal(str, str)
    log_message = Signal(str)

    def __init__(self):
        super().__init__()
        self.stopped = threading.Event()
        self.command_lock = threading.Lock()
        self.refresh_requested = threading.Event()
        self.desired_port = ""
        self.last_status = None

    def connect_port(self, port):
        with self.command_lock:
            self.desired_port = port

    def disconnect_port(self):
        self.connect_port("")

    def stop(self):
        self.stopped.set()

    def refresh_ports(self):
        self.refresh_requested.set()

    def status(self, code, message):
        value = (code, message)
        if value != self.last_status:
            self.last_status = value
            self.connection_changed.emit(code, message)
            self.log_message.emit(message)

    def run(self):
        service = BackendService()
        port = None
        link = None
        opened_port = ""
        next_ports = next_retry = 0
        previous_ports = None
        previous_error = ""
        last_timeline = ""
        try:
            self.status("idle", "等待连接屏幕")
            while not self.stopped.is_set():
                started = time.monotonic()
                if started >= next_ports or self.refresh_requested.is_set():
                    self.refresh_requested.clear()
                    try:
                        ports = [{"port": p.device, "description": p.description,
                                  "preferred": p.vid == 0x303a and p.pid == 0x1001}
                                 for p in list_ports.comports()]
                        ports.sort(key=lambda p: (not p["preferred"], p["port"]))
                        if ports != previous_ports:
                            previous_ports = ports
                            self.ports_changed.emit(ports)
                    except OSError as error:
                        self.log_message.emit(f"串口列表读取失败：{error}")
                    next_ports = started + 2
                with self.command_lock:
                    requested = self.desired_port
                if requested != opened_port:
                    if port is not None:
                        port.close()
                    port = link = None
                    opened_port = ""
                    next_retry = 0
                try:
                    service.ensure(self.stopped)
                    source = get_source("http://127.0.0.1:8765")
                    state = compact_state(source)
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
                            port = serial.Serial(port=None, baudrate=115200, timeout=0.05, write_timeout=2)
                            port.dtr = False
                            port.rts = False
                            port.port = requested
                            port.open()
                            opened_port = requested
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
                            latency = (time.monotonic() - sent) * 1000
                            self.status("connected", f"已连接 {requested} · 正在同步")
                            if last_timeline != link.acknowledged_id:
                                last_timeline = link.acknowledged_id
                                self.log_message.emit(f"屏幕已确认歌词时间轴：{len(state['lyrics']['lines'])} 行")
                    except (OSError, ValueError, TimeoutError) as error:
                        self.status("retry", f"连接中断，将自动重试：{error}")
                        if port is not None:
                            port.close()
                        port = link = None
                        opened_port = requested
                        next_retry = started + 1
                self.snapshot.emit({"source": source, "state": state, "board": board, "latency": latency})
                self.stopped.wait(max(0.01, 0.2 - (time.monotonic() - started)))
        except Exception as error:
            self.status("error", f"同步已停止：{error}")
        finally:
            if port is not None:
                port.close()
            service.close()
