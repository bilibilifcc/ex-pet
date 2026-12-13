"""只读索引 QQ 音乐本地歌词缓存，并调用随附的 MIT QRC 解码器。"""
from __future__ import annotations

import copy
import difflib
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import threading
import time
import unicodedata

# Avoid running the Node decoder alongside a local voice synthesis process.
decode_lock = threading.Lock()

if __package__:
    from .languages import parse_lrc
else:
    from languages import parse_lrc

FILENAME = re.compile(r"^(.*?) - (.*?) - (\d+) - (.*?)_qm(?P<variant>Roma|ts)?\.qrc$", re.I)


def normalize(text):
    return "".join(c for c in unicodedata.normalize("NFKC", text).casefold() if c.isalnum())


def similarity(left, right):
    def forms(value):
        return [normalize(value), normalize(re.sub(r"[（(][^()（）]*[）)]", "", value))]
    return max((difflib.SequenceMatcher(None, a, b).ratio() for a in forms(left) for b in forms(right) if a and b), default=0) if left and right else 0


def discover_directories():
    paths = []
    configured = os.environ.get("QQMUSIC_LYRIC_DIR", "")
    if configured:
        paths.extend(pathlib.Path(p) for p in configured.split(os.pathsep) if p)
    roaming = pathlib.Path(os.environ.get("APPDATA", str(pathlib.Path.home() / "AppData/Roaming"))) / "Tencent/QQMusic"
    # 仅提取缓存路径，不读取账户、Cookie 或播放器数据库。
    config = roaming / "WebkitCachePath.ini"
    try:
        data = config.read_bytes()
        text = data.decode("utf-16") if data.startswith((b"\xff\xfe", b"\xfe\xff")) else data.decode("utf-8-sig", errors="replace")
        match = re.search(r"^Path\s*=\s*(.+)$", text, re.M | re.I)
        if match:
            root = pathlib.Path(os.path.expandvars(match[1].strip().strip('"'))).parent
            paths.append(root / "QQMusicLyricNew")
    except OSError:
        pass
    paths.extend([roaming / "QQMusicLyricNew", pathlib.Path.home() / "Music/QQMusic/LyricNew"])
    unique = {}
    for path in paths:
        if path.is_dir():
            unique[str(path.resolve()).casefold()] = path.resolve()
    return list(unique.values())


class QQMusicCache:
    def __init__(self, directories=None, recursive=False, scan_seconds=2):
        self.recursive = recursive
        self.scan_seconds = scan_seconds
        self.explicit_directories = directories
        self.lock = threading.RLock()
        self.directories = []
        self.entries = []
        self.decoded = {}
        self.scanned_at = float("-inf")
        self.last_error = ""

    def scan(self, force=False):
        with self.lock:
            if not force and time.monotonic() - self.scanned_at < self.scan_seconds:
                return
            self.directories = [pathlib.Path(p) for p in self.explicit_directories] if self.explicit_directories is not None else discover_directories()
            entries = []
            for directory in self.directories:
                try:
                    files = list(directory.rglob("*.qrc") if self.recursive else directory.glob("*.qrc"))
                except OSError:
                    continue
                for path in files:
                    match = FILENAME.match(path.name)
                    if not match or match["variant"]:
                        continue
                    try:
                        stat = path.stat()
                    except OSError:
                        continue
                    translation = path.with_name(path.name[:-7] + "_qmts.qrc")
                    try:
                        trans_stat = translation.stat()
                        trans_stamp = (trans_stat.st_mtime_ns, trans_stat.st_size)
                    except OSError:
                        trans_stamp = (0, 0)
                    entries.append({"id": int(hashlib.sha256(str(path).encode()).hexdigest()[:12], 16),
                                    "trackName": match[2], "artistName": match[1], "albumName": match[4],
                                    "duration": int(match[3]), "source": "QQ 音乐本地缓存",
                                    "translation_path": str(translation), "translation_stamp": trans_stamp,
                                    "cache_path": str(path), "mtime_ns": stat.st_mtime_ns, "size": stat.st_size})
            self.entries = entries
            self.scanned_at = time.monotonic()

    def status(self):
        self.scan()
        with self.lock:
            return {"provider": "qqmusic_cache", "directories": [str(p) for p in self.directories],
                    "song_count": len(self.entries), "last_error": self.last_error,
                    "network_lyrics_enabled": False}

    def search(self, title, artist=""):
        self.scan()
        if not self.directories:
            raise ValueError("未找到 QQ 音乐歌词缓存，可设置 QQMUSIC_LYRIC_DIR 指定目录")
        ranked = []
        query = normalize(title)
        with self.lock:
            for item in self.entries:
                name = normalize(item["trackName"])
                title_score = similarity(title, item["trackName"])
                if title_score < 0.55 and query not in name:
                    continue
                artist_score = similarity(artist, item["artistName"]) if artist else 0
                if artist and artist_score < 0.35:
                    continue
                score = title_score * 0.7 + artist_score * 0.3
                ranked.append((score, item))
            candidates = [copy.deepcopy(item) for _, item in sorted(ranked, key=lambda pair: pair[0], reverse=True)[:30]]
        if not candidates:
            return []
        return self.decode(candidates)

    def decode(self, candidates):
        node = shutil.which("node")
        if not node:
            raise ValueError("未找到 Node.js，无法解析本地 QRC 缓存")
        result = []
        pending = []
        with self.lock:
            for item in candidates:
                key = (item["cache_path"], item["mtime_ns"], item["size"], item["translation_stamp"])
                if key in self.decoded:
                    result.append(copy.deepcopy(self.decoded[key]))
                else:
                    pending.append(item)
        if pending:
            with decode_lock:
                process = subprocess.run(
                    [node, str(pathlib.Path(__file__).with_name("decode_qrc.mjs"))],
                    input=json.dumps([path for item in pending for path in
                                      ([item["cache_path"], item["translation_path"]] if item["translation_stamp"] != (0, 0) else [item["cache_path"]])], ensure_ascii=False),
                    encoding="utf-8", capture_output=True, timeout=25,
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                )
            if process.returncode:
                raise ValueError("本地 QRC 解码器运行失败：" + process.stderr[:200])
            outputs = {row["path"]: row for row in json.loads(process.stdout)}
            for item in pending:
                output = outputs.get(item["cache_path"], {})
                if output.get("error"):
                    with self.lock:
                        self.last_error = f"{pathlib.Path(item['cache_path']).name}：{output['error']}"
                    continue
                item["syncedLyrics"] = output.get("lrc", "")
                translated = outputs.get(item["translation_path"], {})
                item["translatedLyrics"] = translated.get("lrc", "")
                item["translation_lines"] = translated.get("lines") or parse_lrc(item["translatedLyrics"])
                item["plainLyrics"] = ""
                item["qrc_lines"] = output.get("lines", [])
                item["instrumental"] = not item["qrc_lines"] and any(t in output.get("lrc", "") for t in ("纯音乐", "Instrumental"))
                with self.lock:
                    if len(self.decoded) >= 8:
                        self.decoded.pop(next(iter(self.decoded)))
                    self.decoded[(item["cache_path"], item["mtime_ns"], item["size"], item["translation_stamp"])] = copy.deepcopy(item)
                result.append(item)
        order = {item["id"]: index for index, item in enumerate(candidates)}
        return sorted(result, key=lambda item: order[item["id"]])
