"""为实时 LVGL 预览启动独立媒体服务，不占用开发板串口。"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
PORT = 8766


def healthy():
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{PORT}/health", timeout=0.5) as response:
            data = json.load(response)
            return data.get("service") == "LyricsScreen" and {"artwork", "bilingual"}.issubset(data.get("features", []))
    except (OSError, ValueError):
        return False


def main():
    executable = ROOT / "simulator/build/LyricsP4Preview.exe"
    if not executable.exists():
        raise SystemExit("请先运行 scripts\\preview.cmd 构建仿真程序")
    cache = ROOT / ".cache"
    cache.mkdir(exist_ok=True)
    backend = None
    args = sys.argv[1:]
    with (cache / "preview-host.log").open("ab") as log:
        try:
            if "--state-file" not in args and "--api-port" not in args:
                if not healthy():
                    backend = subprocess.Popen(
                        [sys.executable, str(ROOT / "tools/lyrics_host/server.py"), "--port", str(PORT)],
                        stdout=log, stderr=log, cwd=ROOT,
                        env={**os.environ, "PYTHONIOENCODING": "utf-8"},
                        creationflags=subprocess.CREATE_NO_WINDOW,
                    )
                    deadline = time.monotonic() + 15
                    while not healthy():
                        if backend.poll() is not None or time.monotonic() > deadline:
                            raise RuntimeError(f"仿真媒体服务启动失败，请查看 {cache / 'preview-host.log'}")
                        time.sleep(0.15)
                args = ["--api-port", str(PORT), *args]
            return subprocess.call([str(executable), *args], cwd=ROOT)
        finally:
            if backend is not None:
                backend.terminate()
                backend.wait(timeout=5)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
