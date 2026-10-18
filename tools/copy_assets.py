"""把字体资源复制到指定的内存卡根目录，不格式化或删除卡内其他文件。"""
import argparse
import hashlib
from pathlib import Path
import shutil


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description="准备歌词屏内存卡")
    parser.add_argument("destination", type=Path, help="内存卡盘符，例如 G:\\")
    args = parser.parse_args()
    destination = args.destination.resolve(strict=True)
    if not destination.is_dir():
        raise SystemExit("目标必须是已存在的内存卡根目录")
    source = Path(__file__).resolve().parents[1] / "sdcard/fonts"
    target = destination / "fonts"
    target.mkdir(exist_ok=True)
    for item in source.iterdir():
        if not item.is_file():
            continue
        output = target / item.name
        if not output.exists() or digest(item) != digest(output):
            if shutil.disk_usage(target).free < item.stat().st_size:
                raise SystemExit("内存卡剩余空间不足")
            shutil.copyfile(item, output)
        if digest(item) != digest(output):
            raise SystemExit(f"复制后校验失败：{output}")
        print(output)
    print("字体资源复制并校验完成，请安全弹出内存卡。")


if __name__ == "__main__":
    main()
