"""QQ 原文和翻译按时间对齐；翻译不推造逐字时间。"""
import bisect
import copy
import re

MODES = ("original", "chinese", "both")
STAMP = re.compile(r"\[(\d+):(\d{2})(?:[.:](\d{1,3}))?\]")


def parse_lrc(raw):
    offset = re.search(r"\[offset:([+-]?\d+)\]", raw, re.I)
    shift = int(offset[1]) if offset else 0
    rows = []
    for line in raw.splitlines():
        tags = list(STAMP.finditer(line))
        text = STAMP.sub("", line).strip()
        for tag in tags:
            if int(tag[2]) >= 60:
                continue
            at = (int(tag[1]) * 60 + int(tag[2])) * 1000
            at += int((tag[3] or "0").ljust(3, "0")) + shift
            rows.append({"time_ms": max(0, at), "text": text})
    return sorted(rows, key=lambda row: row["time_ms"])


def attach_translations(original, translated):
    # QQ 翻译 LRC 常截断到厘秒，原 QRC 精确到毫秒。只允许20ms误差，不能按行号配对。
    grouped = {}
    for row in translated:
        text = str(row.get("text", "")).strip()
        if text and text != "//":
            group = grouped.setdefault(row["time_ms"], [])
            if text not in group:
                group.append(text)
    stamps = sorted(grouped)
    result = copy.deepcopy(original)
    for row in result:
        row.pop("translation", None)
        index = bisect.bisect_left(stamps, row["time_ms"])
        nearby = stamps[max(0, index - 1):index + 1]
        if not nearby:
            continue
        stamp = min(nearby, key=lambda value: abs(value - row["time_ms"]))
        if abs(stamp - row["time_ms"]) <= 20:
            text = " / ".join(grouped[stamp])
            if text != row["text"]:
                row["translation"] = text
    return result


def project_lyrics(lyrics, mode):
    if mode not in MODES:
        raise ValueError("无效歌词语言模式")
    result = copy.deepcopy(lyrics)
    lines = result.get("lines", [])
    translated = sum(bool(row.get("translation")) for row in lines)
    result["translation_available"] = bool(translated)
    result["display_mode"] = mode
    result["bilingual"] = mode == "both" and bool(translated)
    for row in lines:
        translation = row.get("translation", "")
        if mode == "chinese" and translation:
            row["text"] = translation
            row["words"] = []
            row.pop("translation", None)
    return result
