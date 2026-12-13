"""Qt-free local service. UTF-8 JSON Lines over private stdin/stdout pipes."""

import bisect
import json
import os
import subprocess
import sys
import threading
import tempfile
from datetime import datetime
from pathlib import Path
from dataclasses import asdict, replace

from gui_worker import SyncWorker, decode_lock
from websocket_transport import normalize_url
from music_upload import upload_files, collect_files, qrc_target_stem
from qrc_import import music_stem
from music_upload import MusicPort
from bridge import Link
import base64

ROOT = Path(__file__).resolve().parents[3]
PET = ROOT / "resources" if (ROOT / "bin/qt.conf").is_file() else ROOT.parent.parent / "桌宠制作"
sys.path.insert(0, str(PET))
from desktop_pet.config import SettingsStore
from desktop_pet.database import ConversationStore
from desktop_pet.deepseek import DeepSeekClient, BILINGUAL_RESPONSE_INSTRUCTION
from desktop_pet.device import DeviceStream
from desktop_pet.cpu_voice import VoiceTask, cpu_engine
from desktop_pet.persona import build_system_prompt, load_character_card
from desktop_pet.scheduler import next_active_time, can_start_active_dialogue
from desktop_pet.screen_context import active_message
from desktop_pet.debug import configure_debug

pipe_lock = threading.Lock()


def send(event, **data):
    with pipe_lock:
        print(json.dumps(dict(event=event, **data), ensure_ascii=False), flush=True)


class Callback:
    def __init__(self, fn):
        self.emit = fn


class Task(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.cancelled = threading.Event()

    def requestInterruption(self):
        self.cancelled.set()

    def isInterruptionRequested(self):
        return self.cancelled.is_set()

    def wait(self, ms):
        self.join(ms / 1000)
        return not self.is_alive()


class Output(DeviceStream, Task):
    failed = Callback(lambda message: send("error", message=message))
    delivered = Callback(lambda: send("notice", message="设备已接收语音"))


class Speech(VoiceTask, Task):
    def __init__(self, text, speed, cache, board, ready):
        super().__init__()
        self.engine = cpu_engine()
        self.compute_lock = decode_lock
        self.cache_dir = cache
        self.text, self.speed, self.board = text, speed, board
        self.completed = Callback(ready)
        self.failed = Callback(lambda message: send("error", message=message))


def preview(data):
    if "preview_state" not in data:
        return
    state = data["preview_state"]
    track = state["track"]
    lyrics = state["lyrics"]
    lines = lyrics.get("lines", [])
    index = (
        bisect.bisect_right([r["time_ms"] for r in lines], track["position_ms"] + state["offset_ms"]) - 1
    )

    def line(i):
        if not 0 <= i < len(lines):
            return ""
        item = lines[i]
        if lyrics["bilingual"] and item.get("translation"):
            return item["translation"] + "\n" + item["text"]
        return item["text"]

    send(
        "media",
        track=track,
        lines=[line(index + i) for i in range(-2, 3)],
        bilingual=lyrics["bilingual"],
        count=len(lines),
        latency=data.get("latency"),
    )


def cpu_mode():
    engine = cpu_engine()
    if not engine:
        return "未启用"
    try:
        mode = subprocess.check_output(
            [str(engine / "voice.exe"), "--cpu"], cwd=engine, timeout=3,
            stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW, encoding="ascii",
        ).strip()
    except (OSError, subprocess.SubprocessError, UnicodeError):
        return "检测失败"
    return mode + "（自动）" if mode in ("AVX-512", "AVX2", "SSE2") else "未知"


class Service:
    def __init__(self, cache):
        self.cache = cache
        self.store = SettingsStore(cache / "profile") if os.getenv("LYRICS_NATIVE_TEST") else SettingsStore()
        self.settings = self.store.load()
        configure_debug(self.settings.debug_enabled)
        self.history = ConversationStore(self.store.data_dir / "conversation.sqlite3")
        self.card = load_character_card(PET / "CHARACTER_CARD.md")
        self.device = self.voice = self.audio = None
        self.address = ""
        self.next = next_active_time(self.settings)
        self.chat_cancel = self.upload_cancel = None
        self.monitor = SyncWorker()
        self.monitor.snapshot.connect(preview)
        self.monitor.connection_changed.connect(
            lambda code, message: send("connection", code=code, message=message)
        )
        self.monitor.log_message.connect(lambda message: send("log", message=message))
        self.monitor.start()
        send(
            "init",
            cpu=cpu_mode(),
            settings=asdict(self.settings),
            key=bool(self.store.get_api_key()),
            history=[asdict(m) for m in self.history.recent(40)],
        )

    def stop_voice(self):
        if self.voice:
            self.voice.requestInterruption()
            self.voice = None
        if self.device:
            self.device.stop_output()
        send("silence")

    def play(self):
        if not self.audio:
            return
        if self.device:
            self.device.audio(self.audio)
        else:
            send("play", path=self.audio, volume=self.settings.tts_volume)

    def speak(self, text):
        if not cpu_engine():
            raise RuntimeError("请先安装 CPU 语音引擎")
        if self.voice:
            self.voice.requestInterruption()

        def ready(path, ms):
            if self.voice is task:
                self.audio = path
                send("synthesized", ms=ms)
                self.play()

        task = Speech(
            text,
            max(0.5, min(2, 1 + self.settings.tts_rate * 0.5)),
            self.cache,
            bool(self.device),
            ready,
        )
        self.voice = task
        task.start()

    def chat(self, text, active=False, image=None):
        if self.chat_cancel:
            return
        key = self.store.get_api_key()
        if not key:
            send("error", message="请在对话设置中填写 API Key")
            return
        settings = self.settings
        source = "active" if active else "chat"
        cancel = self.chat_cancel = threading.Event()
        if not active:
            self.history.append("user", text)
        send("busy", busy=True)
        self.next = next_active_time(settings)

        def run():
            try:
                messages = [
                    dict(
                        role="system",
                        content=build_system_prompt(self.card, settings.user_name)
                        + "\n\n"
                        + BILINGUAL_RESPONSE_INSTRUCTION,
                    )
                ]
                messages.extend(
                    dict(role=m.role, content=m.content)
                    for m in self.history.recent(settings.context_message_limit)
                )
                if active:
                    prompt = f"现在是{datetime.now():%Y-%m-%d %H:%M}。结合角色和近期对话，主动说一两句自然简短的话，不要提到定时器或指令。"
                    messages.append(active_message(prompt, image))
                client = DeepSeekClient(
                    replace(settings, model=settings.vision_model) if image else settings, key
                )
                zh, ja, emotion = client.generate_bilingual_reply(messages, cancelled=cancel.is_set)
                if cancel.is_set() or not zh:
                    return
                self.history.append("assistant", zh, source=source)
                send("reply", text=zh, emotion=emotion, active=active)
                if self.device:
                    self.device.text(zh, emotion)
                if settings.tts_enabled and ja and (not active or settings.active_voice):
                    self.speak(ja)
            except Exception as e:
                if not cancel.is_set():
                    send("error", message=str(e))
            finally:
                if self.chat_cancel is cancel:
                    self.chat_cancel = None
                    send("busy", busy=False)

        threading.Thread(target=run, daemon=True).start()

    def dispatch(self, req):
        cmd = req["cmd"]
        if cmd == "sync":
            self.monitor.set_offset_ms(req["offset"])
            self.monitor.set_language_mode(req["mode"])
            try:
                address = normalize_url(req["address"]) if req["address"] else ""
            except ValueError:
                self.monitor.disconnect_device()
                if self.device:
                    threading.Thread(target=self.device.shutdown, daemon=True).start()
                self.device = None
                self.address = ""
                send("invalidAddress")
                raise
            if self.address != address:
                old, self.device = self.device, None
                if old:
                    threading.Thread(target=old.shutdown, daemon=True).start()
                self.address = address
                if address:
                    self.device = Output(address)
            self.monitor.connect_url(address if req["connected"] else "")
            send("address", address=address)
        elif cmd == "set":
            name, value = req["name"], req["value"]
            if name == "api_key":
                self.store.set_api_key(value)
                send("key", key=bool(self.store.get_api_key()))
                return
            settings = replace(self.settings, **{name: value})
            settings.always_on_top = settings.window_level == "top"
            self.store.save(settings)
            self.settings = settings
            if name.startswith("active_"):
                self.next = next_active_time(settings)
            if name == "debug_enabled":
                configure_debug(value)
        elif cmd == "tick":
            now = datetime.now().astimezone()
            if (
                self.settings.active_enabled
                and now >= self.next
                and can_start_active_dialogue(
                    self.settings,
                    now,
                    self.next,
                    self.history.active_count_for_day(now.date().isoformat()),
                    bool(self.chat_cancel),
                    bool(self.store.get_api_key()),
                )
            ):
                self.next = next_active_time(self.settings)
                if self.settings.active_screen_enabled:
                    send("capture")
                else:
                    self.chat("", True)
        elif cmd == "active" and self.settings.active_enabled:
            self.chat("", True, req.get("image") if self.settings.active_screen_enabled else None)
        elif cmd == "chat":
            self.chat(req["text"])
        elif cmd == "stop":
            if self.chat_cancel:
                self.chat_cancel.set()
                self.chat_cancel = None
                send("busy", busy=False)
            self.stop_voice()
        elif cmd == "clear":
            self.history.clear()
            send("cleared")
        elif cmd == "replay":
            self.play()
        elif cmd == "cancelUpload" and self.upload_cancel:
            self.upload_cancel.set()
        elif cmd in ("file", "upload") and self.upload_cancel:
            send("fileError", message="已有传输正在进行")
        elif cmd == "file":
            address = normalize_url(self.address)
            cancel = self.upload_cancel = threading.Event()

            def manage():
                try:
                    with MusicPort(address) as port:
                        link = Link(port)
                        link.exchange(dict(type="file_auth", pin=int(req["pin"])))

                        def operation(kind, **data):
                            if cancel.is_set():
                                raise InterruptedError("已取消")
                            return link.exchange(dict(type="file_" + kind, folder=req["folder"], **data))

                        action = req["action"]
                        if action == "read":
                            dest = Path(req["dest"])
                            with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as temp:
                                path = Path(temp.name)
                            try:
                                with path.open("wb") as fp:
                                    while True:
                                        result = operation("read", name=req["name"], offset=fp.tell())
                                        chunk = base64.b64decode(result["data"], validate=True)
                                        fp.write(chunk)
                                        if fp.tell() == result["size"]:
                                            break
                                        if not chunk or fp.tell() > result["size"]:
                                            raise ValueError("文件读取不完整")
                                        send(
                                            "progress",
                                            message=f"下载中 · {fp.tell()*100//result['size']}%",
                                        )
                                path.replace(dest)
                            finally:
                                path.unlink(missing_ok=True)
                        elif action in ("rename", "remove"):
                            operation(action, name=req["name"], target=req.get("target", ""))
                        files = []
                        while True:
                            result = operation("list", start=len(files))
                            files.extend(result["files"])
                            if not result.get("more"):
                                break
                    self.upload_cancel = None
                    send("files", items=sorted(files), folder=req["folder"])
                except Exception as e:
                    self.upload_cancel = None
                    send("fileError", message=str(e))

            threading.Thread(target=manage, daemon=True).start()
        elif cmd == "prepare":
            files = collect_files(req["paths"])
            send(
                "targets",
                paths=req["paths"],
                targets={str(p): qrc_target_stem(p, files) for p in files if p.suffix.lower() == ".qrc"},
            )
        elif cmd == "upload" and not self.upload_cancel:
            address = normalize_url(self.address)
            targets = {p: music_stem(v) for p, v in req["targets"].items()}
            cancel = self.upload_cancel = threading.Event()

            def upload():
                try:
                    files = upload_files(
                        address,
                        req["paths"],
                        lambda name, n, total: send("progress", message=f"{name} · {n*100//total}%"),
                        cancel,
                        targets,
                        pin=req["pin"],
                        folder=req["folder"],
                    )
                    self.upload_cancel = None
                    send("uploaded", message=f"已导入 {len(files)} 个文件")
                except Exception as e:
                    self.upload_cancel = None
                    send("fileError", message=str(e))

            threading.Thread(target=upload, daemon=True).start()
        elif cmd == "testVoice" and os.getenv("LYRICS_NATIVE_TEST"):
            self.speak(req["text"])

    def close(self):
        for task in (self.upload_cancel, self.chat_cancel):
            if task:
                task.set()
        self.monitor.stop()
        if self.voice:
            self.voice.requestInterruption()
            self.voice.join(2)
        if self.device:
            self.device.shutdown()
        self.monitor.join(3)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        service = Service(Path(tmp))
        try:
            for line in sys.stdin:
                try:
                    request = json.loads(line)
                    if request["cmd"] == "exit":
                        break
                    service.dispatch(request)
                except Exception as e:
                    send("error", message=str(e))
        finally:
            service.close()
