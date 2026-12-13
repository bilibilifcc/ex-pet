"""将用户选择的音乐与同名歌词通过 Wi-Fi 保存到开发板 SD 卡。"""
import base64
import hashlib
from pathlib import Path
import threading
from urllib.parse import urlsplit, urlunsplit

from bridge import Link
from websocket_transport import WebSocketPort
from qrc_import import convert_qrc, qrc_song_stem, QRC_LIMIT

CHUNK_BYTES = 24 * 1024
MAX_AUDIO = 512 * 1024 * 1024
MAX_LYRICS = 512 * 1024
EXTENSIONS = {".mp3", ".wav", ".lrc", ".json", ".qrc"}


def collect_files(paths):
    """音乐可自动携带同名歌词；显式选择的歌词也可以单独上传。"""
    result = []
    seen = set()
    names = set()
    for value in paths:
        path = Path(value).resolve()
        candidates = [path]
        if path.suffix.lower() in {".mp3", ".wav"}:
            candidates += [path.with_suffix(ext) for ext in (".lrc", ".json") if path.with_suffix(ext).is_file()]
            if path.with_suffix(".qrc").is_file() and not path.with_suffix(".json").is_file():
                candidates.append(path.with_suffix(".qrc"))
        for item in candidates:
            if item in seen:
                continue
            if not item.is_file() or item.suffix.lower() not in EXTENSIONS:
                raise ValueError(f"仅支持 MP3、WAV、LRC、JSON 和 QRC 文件：{item.name}")
            name = item.name
            if item.suffix.lower() != ".qrc" and (len(name.encode("utf-8")) > 200 or name.startswith(".") or
                    name.endswith((" ", ".")) or any(ord(c) < 32 or c in '/\\:*?"<>|' for c in name)):
                raise ValueError(f"文件名不受支持或过长：{name}")
            if item.suffix.lower() in {".lrc", ".json"} and item.suffix != item.suffix.lower():
                raise ValueError("歌词扩展名请使用小写 .lrc 或 .json")
            size = item.stat().st_size
            limit = MAX_AUDIO if item.suffix.lower() in {".mp3", ".wav"} else QRC_LIMIT if item.suffix.lower() == ".qrc" else MAX_LYRICS
            if not 0 < size <= limit:
                raise ValueError(f"文件为空或超过大小限制：{name}")
            if name.casefold() in names:
                raise ValueError(f"有多个同名文件，请先重命名：{name}")
            names.add(name.casefold())
            seen.add(item)
            result.append(item)
    if not result:
        raise ValueError("请选择要导入的音乐或歌词")
    return result


def qrc_target_stem(path, files):
    audio = [p for p in files if p.suffix.lower() in {".mp3", ".wav"}]
    matching = [p for p in audio if p.stem.casefold() == path.stem.casefold()]
    if len(matching) == 1:
        return matching[0].stem
    if len(audio) == 1 and sum(p.suffix.lower() == ".qrc" for p in files) == 1:
        return audio[0].stem
    return qrc_song_stem(path)


def prepare_files(paths, qrc_targets=None, stopped=None, progress=None):
    files = collect_files(paths)
    result = []
    names = set()
    targets = {str(Path(key).resolve()): value for key, value in (qrc_targets or {}).items()}
    for path in files:
        if stopped and stopped.is_set():
            raise InterruptedError("导入已取消")
        if path.suffix.lower() == ".qrc":
            if progress:
                progress("QRC 转换 · " + path.name, 0, 1)
            stem = targets.get(str(path), qrc_target_stem(path, files))
            path = convert_qrc(path, stem, stopped=stopped)
        if path.name.casefold() in names:
            raise ValueError(f"转换后出现同名文件，请只选择一份配套歌词：{path.name}")
        names.add(path.name.casefold())
        result.append(path)
    return result


class MusicPort(WebSocketPort):
    def __init__(self, address):
        super().__init__(address)
        parsed = urlsplit(self.url)
        self.url = urlunsplit((parsed.scheme, parsed.netloc, "/music", "", ""))


def upload_files(address, paths, progress=None, stopped=None, qrc_targets=None, *, pin=None, folder="musics"):
    stopped = stopped or threading.Event()
    # 所有 QRC 在建立连接和写卡前转换、校验，失败时不会开始本批上传。
    if folder == "musics":
        paths = prepare_files(paths, qrc_targets, stopped, progress)
    elif folder in ("fonts", "pet", "clocks/nixie"):
        paths = [Path(p) for p in paths]
        if any(not p.is_file() or not 0 < p.stat().st_size <= MAX_AUDIO for p in paths):
            raise ValueError("资源为空、不可读或超过 512 MB")
    else:
        raise ValueError("不支持的文件夹")
    sizes = [path.stat().st_size for path in paths]
    total = sum(sizes)
    done = 0

    def check_cancel():
        if stopped.is_set():
            raise InterruptedError("导入已取消；尚未完成的文件不会进入歌曲列表")

    with MusicPort(address) as port:
        link = Link(port)
        hello = link.exchange({"type": "hello"})
        if hello.get("music_capability") == "sd_files_v2":
            link.exchange({"type": "file_auth", "pin": int(pin or 0)})
        elif hello.get("music_capability") != "sd_music_v1":
            raise ValueError("开发板固件尚不支持音乐导入")
        try:
            for path, size in zip(paths, sizes):
                check_cancel()
                digest = hashlib.sha256()
                # 整个传输持有同一文件句柄，前后检查，避免本机修改造成不完整导入。
                with path.open("rb") as source:
                    while data := source.read(1024 * 1024):
                        check_cancel()
                        digest.update(data)
                    source.seek(0)
                    link.exchange({"type": "music_begin", "folder": folder, "name": path.name, "size": size, "sha256": digest.hexdigest()})
                    sent = 0
                    while data := source.read(CHUNK_BYTES):
                        check_cancel()
                        reply = link.exchange({"type": "music_chunk", "offset": sent,
                                               "data": base64.b64encode(data).decode("ascii")})
                        sent += len(data)
                        if reply.get("offset") != sent:
                            raise ValueError("开发板确认的文件偏移不一致")
                        if progress:
                            progress(path.name, done + sent, total)
                    if sent != size:
                        raise ValueError("传输时本机文件发生变化，请重新导入")
                    link.exchange({"type": "music_commit"})
                done += size
                if progress:
                    progress(path.name, done, total)
        except BaseException:
            try:
                link.exchange({"type": "music_abort"})
            except (OSError, ValueError, TimeoutError):
                pass
            raise
    return paths
