"""Windows 媒体会话 → 歌词 → 本地 JSON API，供 LVGL 仿真和后续屏幕接入。"""
from __future__ import annotations

import argparse
import asyncio
import bisect
import copy
import datetime as dt
import json
import logging
import re
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

if __package__:
    from .qq_cache import QQMusicCache, similarity
    from .artwork import ArtworkStore, read_thumbnail
    from .languages import parse_lrc, attach_translations, project_lyrics, MODES
else:
    from qq_cache import QQMusicCache, similarity
    from artwork import ArtworkStore, read_thumbnail
    from languages import parse_lrc, attach_translations, project_lyrics, MODES


def match_score(track: dict, result: dict) -> float:
    title = similarity(track["title"], result.get("trackName", ""))
    artist = similarity(track.get("artist", ""), result.get("artistName", ""))
    duration = track.get("duration_ms", 0) / 1000
    delta = abs(duration - (result.get("duration") or 0))
    timing = max(0, 1 - delta / 10) if duration else 0.5
    return round(title * 0.55 + artist * 0.3 + timing * 0.15, 3)


def read_cache_settings():
    # 与 Windows 上同步助手的 QSettings 共享设置，独立仿真无需安装 Qt。
    try:
        import winreg
    except ImportError:
        return "", False, 2

    def value(key, name, default):
        try:
            return winreg.QueryValueEx(key, name)[0]
        except FileNotFoundError:
            return default

    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\LyricsScreen\SyncAssistant") as key:
            directory = value(key, "lyrics_dir", "")
            recursive = str(value(key, "lyrics_recursive", False)).lower() in ("true", "1")
            interval = int(value(key, "lyrics_scan_seconds", 2))
            return directory, recursive, max(1, min(300, interval))
    except (OSError, TypeError, ValueError):
        return "", False, 2


class Bridge:
    def __init__(self, provider=None):
        self.provider = provider if provider is not None else QQMusicCache()
        self.cache_options = ("", False, 2)
        self.next_lookup = 0.0
        self.lock = threading.RLock()
        self.track = {}
        self.sessions = []
        self.selected = ""
        self.key = None
        self.generation = 0
        self.lyrics = {"status": "idle", "source": "", "lines": [], "plain": "", "message": "等待媒体播放"}
        self.search = {"status": "idle", "results": [], "error": "", "query": ""}
        self.search_generation = 0
        self.results = {}
        self.media_error = ""
        self.command_error = ""
        self.demo = False
        self.demo_start = 0.0
        self.offset_ms = 0
        self.display_mode = "original"
        self.artwork = ArtworkStore()

    def refresh_cache_settings(self):
        options = read_cache_settings()
        with self.lock:
            if options == self.cache_options:
                return
            directory, recursive, scan_seconds = options
            self.provider = QQMusicCache([directory] if directory else None, recursive, scan_seconds)
            self.cache_options = options
            self.key = None
            self.generation += 1
            self.search_generation += 1
            self.results = {}
            self.search = {"status": "idle", "results": [], "error": "", "query": ""}

    def update_track(self, track: dict, sessions: list[dict]):
        with self.lock:
            self.sessions = sessions
            if self.demo:
                return
            key = tuple(track.get(k, "") for k in ("session_id", "title", "artist", "album"))
            self.artwork.select(key if track.get("title") else None)
            self.track = track
            if key == self.key and (self.lyrics["status"] not in ("not_found", "error") or time.monotonic() < self.next_lookup):
                return
            self.next_lookup = time.monotonic() + 3
            self.key = key
            self.generation += 1
            generation = self.generation
            self.offset_ms = 0
            self.lyrics = {"status": "idle", "source": "", "lines": [], "plain": "", "message": "等待媒体播放"}
            if not track.get("title"):
                return
            if not track.get("artist"):
                self.lyrics["message"] = "媒体未提供歌手信息，请手动搜索或导入 LRC"
                return
            self.lyrics.update(status="loading", message="正在匹配 QQ 音乐本地歌词缓存…")
        threading.Thread(target=self._auto_lookup, args=(copy.deepcopy(track), generation), daemon=True).start()

    def _auto_lookup(self, track, generation):
        try:
            results = self.provider.search(track["title"], track["artist"])
            results.sort(key=lambda item: match_score(track, item), reverse=True)
            with self.lock:
                if generation != self.generation or self.demo:
                    return
                if results and match_score(track, results[0]) >= 0.83:
                    self._apply(results[0])
                else:
                    self.lyrics.update(status="not_found", message="缓存中暂无匹配歌词，请让 QQ 音乐显示该曲歌词后重试")
        except Exception as exc:
            with self.lock:
                if generation == self.generation:
                    self.lyrics.update(status="error", message=f"歌词查询失败：{exc}")

    def _apply(self, item, source=None):
        source = source or item.get("source", "QQ 音乐本地缓存")
        raw = item.get("syncedLyrics") or ""
        lines = copy.deepcopy(item.get("qrc_lines")) or parse_lrc(raw)
        translations = item.get("translation_lines") or parse_lrc(item.get("translatedLyrics") or "")
        lines = attach_translations(lines, translations)
        instrumental = bool(item.get("instrumental"))
        self.lyrics = {
            "status": "synced" if lines else ("instrumental" if instrumental else "plain" if item.get("plainLyrics") else "not_found"),
            "source": source, "cache_path": item.get("cache_path", ""),
            "lines": lines, "plain": item.get("plainLyrics") or "",
            "title": item.get("trackName", ""), "artist": item.get("artistName", ""),
            "message": "逐行同步歌词" if lines else "纯音乐" if instrumental else "无时间轴歌词" if item.get("plainLyrics") else "未找到歌词",
        }

    def start_search(self, title, artist):
        if not title.strip():
            raise ValueError("请输入歌名")
        with self.lock:
            self.search_generation += 1
            generation = self.search_generation
            self.search = {"status": "loading", "results": [], "error": "", "query": title}
            self.results = {}
        def worker():
            try:
                results = self.provider.search(title, artist)
                with self.lock:
                    if generation != self.search_generation:
                        return
                    self.results = {str(item["id"]): item for item in results}
                    self.search = {"status": "ready", "error": "", "query": title, "results": [
                        {"id": item["id"], "title": item.get("trackName", ""), "artist": item.get("artistName", ""),
                         "duration": item.get("duration"), "synced": bool(item.get("qrc_lines"))}
                        for item in results]}
            except Exception as exc:
                with self.lock:
                    if generation == self.search_generation:
                        self.search = {"status": "error", "results": [], "error": str(exc), "query": title}
        threading.Thread(target=worker, daemon=True).start()

    def command(self, path, body):
        with self.lock:
            if path == "/api/session":
                session = str(body.get("id", ""))
                if session and session not in [s["id"] for s in self.sessions]:
                    raise ValueError("媒体会话已失效")
                self.selected = session
                self.demo = False
                self.key = None
                self.generation += 1
                self.track = {}
                self.artwork.select(None)
                self.lyrics = {"status": "idle", "source": "", "lines": [], "plain": "", "message": "正在切换媒体会话"}
            elif path == "/api/lyrics/select":
                item = self.results.get(str(body.get("id", "")))
                if not item:
                    raise ValueError("请先搜索并选择有效结果")
                self.generation += 1
                self._apply(item)
            elif path == "/api/lyrics/import":
                raw = str(body.get("lrc", ""))
                if not parse_lrc(raw):
                    raise ValueError("LRC 中没有有效时间标签")
                self.generation += 1
                self._apply({"syncedLyrics": raw, "trackName": self.track.get("title", "本地 LRC")}, "本地 LRC")
            elif path == "/api/display":
                mode = body.get("mode")
                if mode not in MODES:
                    raise ValueError("无效歌词语言模式")
                self.display_mode = mode
                if "offset_ms" in body:
                    self.offset_ms = max(-600000, min(600000, int(body["offset_ms"])))
            elif path == "/api/offset":
                self.offset_ms = max(-60000, min(60000, int(body.get("offset_ms", 0))))
            elif path == "/api/demo":
                self.artwork.select(None)
                self.demo = bool(body.get("enabled", True))
                self.generation += 1
                self.key = None
                if self.demo:
                    self.demo_start = time.monotonic()
                    self.track = {"title": "把此刻写成一行光", "artist": "LyricsScreen · 原创演示", "album": "LVGL / 1280 × 452", "session_id": "demo", "status": "playing", "duration_ms": 60000, "position_ms": 0, "sampled_at": time.monotonic(), "rate": 1}
                    self._apply({"syncedLyrics": "[00:00.00]让旋律在桌面上轻轻流淌\n[00:05.00]把此刻写成一行光\n[00:10.00]时间走过，字句随之点亮\n[00:15.00]小小屏幕也装得下远方\n[00:20.00]每一个停顿，都有回响\n[00:30.00]等待下一段旋律到访\n[00:45.00]让音乐与文字相遇", "trackName": self.track["title"]}, "原创演示 / 非真实播放")
                else:
                    self.track = {}
                    self.lyrics = {"status": "idle", "source": "", "lines": [], "plain": "", "message": "等待系统媒体会话"}
            else:
                raise KeyError(path)

    def snapshot(self):
        with self.lock:
            track = copy.deepcopy(self.track)
            lyrics = project_lyrics(self.lyrics, self.display_mode)
            if track:
                position = track.get("position_ms", 0)
                if self.demo:
                    position = int((time.monotonic() - self.demo_start) * 1000) % 60000
                elif track.get("status") == "playing":
                    position += max(0, time.monotonic() - track.get("sampled_at", time.monotonic())) * 1000 * track.get("rate", 1)
                duration = track.get("duration_ms", 0)
                track["position_ms"] = int(max(0, min(position, duration) if duration else position))
                track.pop("sampled_at", None)
                stamps = [line["time_ms"] for line in lyrics["lines"]]
                index = bisect.bisect_right(stamps, track["position_ms"] + self.offset_ms) - 1
            else:
                index = -1
            lyrics["current_index"] = index
            lyrics["current"] = lyrics["lines"][index]["text"] if index >= 0 else ""
            return {"schema_version": 1, "mode": "demo" if self.demo else "live", "track": track,
                    "artwork": self.artwork.metadata(),
                    "lyrics": lyrics, "sessions": copy.deepcopy(self.sessions), "selected_session": self.selected,
                    "offset_ms": self.offset_ms, "media_error": self.media_error,
                    "command_error": self.command_error, "search": copy.deepcopy(self.search),
                    "cache": self.provider.status()}


async def poll_media(bridge: Bridge, stop: threading.Event):
    from winrt.windows.media.control import GlobalSystemMediaTransportControlsSessionManager as Manager
    manager = await Manager.request_async()
    previous_cover_key = None
    next_cover_attempt = 0
    while not stop.is_set():
        try:
            bridge.refresh_cache_settings()
            sessions = list(manager.get_sessions())
            with bridge.lock:
                selected = bridge.selected
            current = manager.get_current_session()
            active = next((s for s in sessions if s.source_app_user_model_id == selected), None) if selected else current
            entries = []
            track = {}
            active_properties = None
            for session in sessions:
                try:
                    props = await asyncio.wait_for(session.try_get_media_properties_async(), timeout=2)
                    info = session.get_playback_info()
                    status = {4: "playing", 5: "paused", 3: "stopped", 6: "changing"}.get(int(info.playback_status), "stopped")
                    sid = session.source_app_user_model_id
                    entries.append({"id": sid, "title": props.title, "artist": props.artist, "status": status})
                    if active and sid == active.source_app_user_model_id:
                        active_properties = props
                        timeline = session.get_timeline_properties()
                        position = timeline.position.total_seconds() * 1000
                        rate = info.playback_rate if info.playback_rate is not None else 1
                        if status == "playing":
                            updated = timeline.last_updated_time
                            age = (dt.datetime.now(dt.timezone.utc) - updated).total_seconds()
                            if 0 <= age <= max(300, timeline.end_time.total_seconds()):
                                position += age * 1000 * rate
                        track = {"session_id": sid, "title": props.title, "artist": props.artist,
                                 "album": props.album_title, "status": status, "position_ms": position,
                                 "duration_ms": timeline.end_time.total_seconds() * 1000,
                                 "sampled_at": time.monotonic(), "rate": rate}
                except Exception as exc:
                    logging.debug("媒体会话暂时不可用：%s", exc)
            with bridge.lock:
                bridge.media_error = "" if not selected or track else "所选播放器已退出，请切换到自动媒体会话"
            bridge.update_track(track, entries)
            cover_key = tuple(track.get(k, "") for k in ("session_id", "title", "artist", "album")) if track.get("title") else None
            with bridge.lock:
                need_cover = not bridge.demo and (cover_key != previous_cover_key or
                    (not bridge.artwork.identity and time.monotonic() >= next_cover_attempt))
            if need_cover and active_properties is not None:
                previous_cover_key = cover_key
                next_cover_attempt = time.monotonic() + 4
                try:
                    data = await asyncio.wait_for(read_thumbnail(active_properties.thumbnail), timeout=2)
                    with bridge.lock:
                        if not bridge.demo:
                            bridge.artwork.update(cover_key, data)
                except Exception as exc:
                    logging.debug("媒体封面暂不可用：%s", exc)
        except Exception as exc:
            with bridge.lock:
                bridge.media_error = f"读取 Windows 媒体会话失败：{exc}"
            bridge.update_track({}, [])
        await asyncio.sleep(0.4)


def make_handler(bridge):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            logging.debug(fmt, *args)

        def respond(self, code, data):
            payload = json.dumps(data, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

        def do_GET(self):
            path = urllib.parse.urlsplit(self.path).path
            if path == "/health":
                self.respond(200, {"service": "LyricsScreen", "ok": True, "features": ["artwork", "bilingual"]})
            elif path == "/api/cover":
                identity = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query).get("id", [""])[0]
                with bridge.lock:
                    cover = bridge.artwork.get(identity)
                if not cover:
                    self.respond(404, {"error": "该歌曲封面已失效或不可用"})
                else:
                    payload, mime = cover
                    self.send_response(200)
                    self.send_header("Content-Type", mime)
                    self.send_header("Content-Length", str(len(payload)))
                    self.send_header("Cache-Control", "private, max-age=3600")
                    self.end_headers()
                    self.wfile.write(payload)
            elif path == "/api/state":
                self.respond(200, bridge.snapshot())
            elif path == "/api/sessions":
                self.respond(200, bridge.snapshot()["sessions"])
            elif path == "/api/cache":
                self.respond(200, bridge.provider.status())
            elif path == "/api/lyrics":
                self.respond(200, bridge.snapshot()["lyrics"])
            elif path == "/api/search":
                self.respond(200, bridge.snapshot()["search"])
            else:
                self.respond(404, {"error": "接口不存在"})

        def do_POST(self):
            try:
                if self.headers.get("Origin"):
                    raise ValueError("本地接口不接受浏览器跨来源写入")
                size = int(self.headers.get("Content-Length", "0"))
                if size <= 0 or size > 256000:
                    raise ValueError("JSON 请求体需在 1 至 256000 字节之间")
                body = json.loads(self.rfile.read(size).decode("utf-8"))
                if not isinstance(body, dict):
                    raise ValueError("请求体必须是 JSON 对象")
                if self.path == "/api/search":
                    bridge.start_search(str(body.get("title", "")), str(body.get("artist", "")))
                else:
                    bridge.command(self.path, body)
                with bridge.lock:
                    bridge.command_error = ""
                self.respond(202, {"ok": True})
            except KeyError:
                self.respond(404, {"error": "接口不存在"})
            except (ValueError, TypeError) as exc:
                with bridge.lock:
                    bridge.command_error = str(exc)
                self.respond(400, {"error": str(exc)})
    return Handler


def start_media(port, demo=False):
    bridge = Bridge()
    bridge.refresh_cache_settings()
    if demo:
        bridge.command("/api/demo", {"enabled": True})
    stop = threading.Event()
    def media_worker():
        try:
            asyncio.run(poll_media(bridge, stop))
        except Exception as exc:
            with bridge.lock:
                bridge.media_error = f"媒体服务启动失败：{exc}"
    server = ThreadingHTTPServer(("127.0.0.1", port), make_handler(bridge))
    threading.Thread(target=media_worker, daemon=True).start()
    return server, stop


def main():
    parser = argparse.ArgumentParser(description="Windows 系统媒体与歌词 API")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--demo", action="store_true", help="使用明确标记的原创演示歌词")
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    server, stop = start_media(args.port, args.demo)
    logging.info("歌词服务已启动：http://127.0.0.1:%s/api/state", args.port)
    try:
        server.serve_forever(poll_interval=0.25)
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        server.server_close()


if __name__ == "__main__":
    main()
