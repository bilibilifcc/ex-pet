"""在电脑端生成 P4 可直接显示的 RGB565 封面和模糊背景。"""
import hashlib
import io
import struct
import time
import urllib.request
from PIL import Image, ImageFilter, ImageOps, UnidentifiedImageError

TOTAL_BYTES = 216 * 216 * 2 + 320 * 113 * 2


def palette(image):
    buckets = {}
    neutral = [0, 0, 0]
    count = 0
    for r, g, b, a in list(image.convert("RGBA").getdata())[::7]:
        if a < 128:
            continue
        count += 1
        for i, value in enumerate((r, g, b)):
            neutral[i] += value
        maximum, minimum = max(r, g, b), min(r, g, b)
        if maximum < 45 or maximum - minimum < 20:
            continue
        weight = .3 + (maximum - minimum) / maximum
        bucket = buckets.setdefault((r >> 5, g >> 5, b >> 5), [0., 0., 0., 0.])
        bucket[0] += weight
        for i, value in enumerate((r, g, b), 1):
            bucket[i] += value * weight
    if not count:
        return 0x25473f, 0xacf1ca
    if buckets:
        bucket = max(buckets.values(), key=lambda v: v[0])
        rgb = [int(v / bucket[0] + .5) for v in bucket[1:]]
    else:
        rgb = [v // count for v in neutral]
    dominant = rgb[0] << 16 | rgb[1] << 8 | rgb[2]
    for step in range(13):
        fraction = .6 - step * .05
        accent = [int(v * fraction + 255 * (1 - fraction) + .5) for v in rgb]
        if sum(v * w for v, w in zip(accent, (.2126, .7152, .0722))) >= 175:
            break
    return dominant, accent[0] << 16 | accent[1] << 8 | accent[2]


def rgb565(image):
    result = bytearray(image.width * image.height * 2)
    for offset, (r, g, b) in enumerate(image.convert("RGB").getdata()):
        struct.pack_into("<H", result, offset * 2, ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return bytes(result)


def prepare(encoded):
    if len(encoded) > 4 * 1024 * 1024:
        raise ValueError("封面文件过大")
    with Image.open(io.BytesIO(encoded)) as source:
        if source.format not in ("JPEG", "PNG") or max(source.size) > 4096 or source.width * source.height > 16000000:
            raise ValueError("封面格式或尺寸不支持")
        # Reduce large covers before allocating rotated and RGBA copies.
        source.thumbnail((768, 768), Image.Resampling.LANCZOS)
        source = ImageOps.exif_transpose(source).convert("RGBA")
        cover = ImageOps.fit(source, (216, 216), method=Image.Resampling.LANCZOS)
        dominant, accent = palette(cover)
        # 与仿真相同的低分辨率模糊，再交给 LVGL 放大四倍。
        background = ImageOps.fit(source.convert("RGB"), (320, 113), method=Image.Resampling.LANCZOS)
        background = background.filter(ImageFilter.GaussianBlur(9))
        background = Image.blend(Image.new("RGB", background.size, (16, 26, 33)), background, .27)
        opaque = Image.new("RGBA", cover.size, (16, 26, 33, 255))
        opaque.alpha_composite(cover)
        data = rgb565(opaque) + rgb565(background)
    identity = hashlib.sha256(data + struct.pack("<II", accent, dominant)).hexdigest()
    return {"id": identity, "data": data, "accent": accent, "dominant": dominant}


class ArtworkCache:
    def __init__(self):
        self.source_id = ""
        self.asset = None
        self.retry_at = 0

    def get(self, source, api):
        info = source.get("artwork") or {}
        identity = info.get("id", "") if info.get("available") else ""
        if identity != self.source_id:
            self.source_id, self.asset, self.retry_at = identity, None, 0
        if not identity or self.asset is not None or time.monotonic() < self.retry_at:
            return self.asset
        self.retry_at = time.monotonic() + 4
        # 只访问已配置的本地媒体 API，不接受元数据中的任意 URL。
        if len(identity) != 64 or any(c not in "0123456789abcdef" for c in identity):
            return None
        try:
            with urllib.request.urlopen(api.rstrip("/") + "/api/cover?id=" + identity, timeout=2) as response:
                self.asset = prepare(response.read(4 * 1024 * 1024 + 1))
        except (OSError, ValueError, UnidentifiedImageError):
            return None
        return self.asset
