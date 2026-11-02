"""Pack a 4x2 transparent expression sheet into SD and desktop assets."""
import argparse
from pathlib import Path
import shutil
import struct
import zlib
from PIL import Image

EMOTIONS = ("neutral", "happy", "smug", "shy", "angry", "sad", "surprised")
ROOT = Path(__file__).resolve().parents[1]


def build(sheet_path, desktop_project=None):
    sheet = Image.open(sheet_path).convert("RGBA")
    if sheet.getextrema()[3][0] == 255:
        raise ValueError("Sprite sheet must have transparency")
    out = ROOT / "assets/pet/expressions"
    out.mkdir(parents=True, exist_ok=True)
    payload = bytearray()
    for index, emotion in enumerate(EMOTIONS):
        col, row = index % 4, index // 4
        cell = sheet.crop((round(col * sheet.width / 4), round(row * sheet.height / 2),
                           round((col+1) * sheet.width / 4), round((row+1) * sheet.height / 2)))
        # Ignore near-invisible alpha speckles when finding cell bounds; preserve artwork alpha.
        box = cell.getchannel("A").point(lambda alpha: 255 if alpha > 8 else 0).getbbox()
        if not box:
            raise ValueError(f"Empty cell: {emotion}")
        if box[0] == 0 or box[1] == 0 or box[2] == cell.width or box[3] == cell.height:
            raise ValueError(f"Sprite touches cell boundary: {emotion}")
        sprite = cell.crop(box)
        sprite.thumbnail((288, 432), Image.Resampling.LANCZOS)
        canvas = Image.new("RGBA", (320, 480))
        canvas.alpha_composite(sprite, ((320-sprite.width)//2, 456-sprite.height))
        output = out / f"{emotion}.png"
        canvas.save(output)
        payload.extend(canvas.tobytes("raw", "BGRA"))
        if desktop_project:
            destination = desktop_project / "assets/character_chibi" / emotion / "kisaki.png"
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(output, destination)
    destination = ROOT / "sdcard/pet/yueshefei.bin"
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(b"PET1" + struct.pack("<II", len(payload), zlib.crc32(payload)) + payload)
    print(f"{destination}: {len(payload)} payload bytes, CRC32 {zlib.crc32(payload):08x}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sheet", type=Path)
    parser.add_argument("--desktop-project", type=Path)
    args = parser.parse_args()
    build(args.sheet, args.desktop_project)
