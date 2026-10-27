"""将已注明来源的辉光管 PNG 转为开机加载的 RGB565 包，不生成新画面。"""
from array import array
import hashlib
from pathlib import Path
import struct
import sys
import zlib
from PIL import Image


def rgb565(image):
    raw = image.convert('RGB').tobytes()
    pixels = array('H', ((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
                         for r, g, b in zip(raw[0::3], raw[1::3], raw[2::3])))
    if sys.byteorder != 'little':
        pixels.byteswap()
    return pixels.tobytes()


def main():
    target = Path(__file__).resolve().parents[1] / 'sdcard/clocks/nixie'
    frames = []
    for digit in range(10):
        with Image.open(target / 'source' / f'{digit}.png') as image:
            frames.append(rgb565(image.resize((138, 400), Image.Resampling.LANCZOS)))
    with Image.open(target / 'source/dot.png') as image:
        # 保留完整玻璃管与原图右下角的小数点，与数字管统一尺寸。
        frames.append(rgb565(image.resize((138, 400), Image.Resampling.LANCZOS)))
    payload = b''.join(frames)
    header = struct.pack('<4s6HI', b'NXI2', 138, 400, 10, 138, 400, 0, zlib.crc32(payload))
    result = target / 'nixie.bin'
    result.write_bytes(header + payload)
    (target / 'SHA256SUMS').write_text(f'{hashlib.sha256(result.read_bytes()).hexdigest()}  nixie.bin\n', encoding='ascii')
    print(f'{result}: {result.stat().st_size} bytes')


if __name__ == '__main__':
    main()
