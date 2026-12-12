"""只读解码本地 QRC，导出开发板使用的逐字 JSON，不修改 QQ 缓存。"""
import hashlib
import os
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from lyrics_host.languages import attach_translations, parse_lrc

ROOT = Path(__file__).resolve().parents[1]
QRC_LIMIT = 2_000_000
JSON_LIMIT = 512 * 1024
CACHE_NAME = re.compile(r"^(.*?) - (.*?) - (\d+) - (.*?)_qm(?P<variant>Roma|ts)?$", re.I)


def qrc_song_stem(path):
    match = CACHE_NAME.fullmatch(Path(path).stem)
    return match[2] if match else Path(path).stem


def music_stem(value):
    value = value.strip()
    if Path(value).suffix.lower() in {".mp3", ".wav"}:
        value = value[:-4]
    if (not value or value.startswith(".") or value.endswith((" ", ".")) or
            len((value + ".json").encode("utf-8")) > 200 or
            any(ord(c) < 32 or c in '/\\:*?"<>|' for c in value)):
        raise ValueError("请填写有效的配套音乐文件名，不包含目录，连同.json不超过200个UTF-8字节")
    return value


def _decode(paths):
    node = shutil.which("node")
    if not node:
        raise ValueError("未找到 Node.js，无法转换 QRC；请安装后重启上位机")
    try:
        result = subprocess.run([node, str(ROOT / "tools/lyrics_host/decode_qrc.mjs")],
            input=json.dumps([str(p) for p in paths], ensure_ascii=False), encoding="utf-8",
            capture_output=True, timeout=25, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    except subprocess.TimeoutExpired as error:
        raise ValueError("QRC 转换超时，请检查文件后重试") from error
    if result.returncode:
        raise ValueError("QRC 解码器运行失败：" + result.stderr[:200])
    try:
        return {row["path"]: row for row in json.loads(result.stdout)}
    except (ValueError, TypeError, KeyError) as error:
        raise ValueError("QRC 解码器返回的数据无效") from error


def convert_qrc(path, stem=None, output_root=None, stopped=None):
    path = Path(path).resolve()
    if stopped and stopped.is_set():
        raise InterruptedError("导入已取消")
    match = CACHE_NAME.fullmatch(path.stem)
    if match and match["variant"]:
        raise ValueError("请选择原文 _qm.qrc；同目录 _qmts.qrc 翻译会自动合并")
    target = music_stem(stem if stem is not None else qrc_song_stem(path))
    if not path.is_file() or not 0 < path.stat().st_size <= QRC_LIMIT:
        raise ValueError(f"QRC 文件不存在、为空或超过2 MB：{path.name}")
    sources = [path]
    if path.name.lower().endswith("_qm.qrc"):
        translated = path.with_name(path.name[:-7] + "_qmts.qrc")
        if translated.is_file():
            if not 0 < translated.stat().st_size <= QRC_LIMIT:
                raise ValueError("配套翻译 QRC 为空或超过2 MB")
            sources.append(translated)
    # 每种源文件组合与目标歌名使用独立输出目录；不会覆盖用户自己的 JSON。
    digest = hashlib.sha256(target.encode("utf-8"))
    for source in sources:
        digest.update(b"\0")
        digest.update(source.read_bytes())
    decoded = _decode(sources)
    if stopped and stopped.is_set():
        raise InterruptedError("导入已取消")
    original = decoded.get(str(path), {})
    if original.get("error"):
        raise ValueError("QRC 转换失败：" + original["error"])
    lines = original.get("lines") or parse_lrc(original.get("lrc", ""))
    if not lines:
        raise ValueError("QRC 中未找到可同步的歌词时间轴")
    if len(sources) > 1:
        translation = decoded.get(str(sources[1]), {})
        if translation.get("error"):
            raise ValueError("翻译 QRC 转换失败：" + translation["error"])
        lines = attach_translations(lines, translation.get("lines") or parse_lrc(translation.get("lrc", "")))
    if len(lines) > 2000 or sum(len(row.get("words", [])) for row in lines) > 20000:
        raise ValueError("QRC 时间轴超过开发板支持的2000行／20000个逐字片段")
    payload = json.dumps({"lines": lines}, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    if len(payload) > JSON_LIMIT:
        raise ValueError("转换后的歌词超过开发板512 KiB限制")
    cache = ROOT / ".cache/music-import"
    if (ROOT / "bin/qt.conf").is_file():
        cache = Path(os.getenv("LOCALAPPDATA") or Path.home()) / "LyricsScreen/music-import"
    directory = Path(output_root or cache) / digest.hexdigest()[:24]
    directory.mkdir(parents=True, exist_ok=True)
    destination = directory / (target + ".json")
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=directory, prefix=".qrc-", suffix=".tmp", delete=False) as file:
            temporary = Path(file.name)
            file.write(payload)
        temporary.replace(destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)
    return destination
