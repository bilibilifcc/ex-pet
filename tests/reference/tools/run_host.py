"""启动本地歌词服务，桥接器退出后回收本次创建的服务。"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]


def healthy():
    try:
        with urllib.request.urlopen("http://127.0.0.1:8765/health", timeout=0.5) as response:
            return json.load(response).get("service") == "LyricsScreen"
    except (OSError, ValueError):
        return False


def main():
    cache = ROOT / ".cache"
    cache.mkdir(exist_ok=True)
    backend = None
    with (cache / "lyrics-host.log").open("ab") as log:
        try:
            if not any(arg in sys.argv for arg in ("--help", "-h")) and not healthy():
                backend = subprocess.Popen(
                    [sys.executable, str(ROOT / "tools/lyrics_host/server.py")],
                    stdout=log, stderr=log, cwd=ROOT,
                    env={**os.environ, "PYTHONIOENCODING": "utf-8"},
                    creationflags=subprocess.CREATE_NO_WINDOW,
                )
                deadline = time.monotonic() + 15
                while not healthy():
                    if backend.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError(f"歌词服务启动失败，请查看 {cache / 'lyrics-host.log'}")
                    time.sleep(0.2)
            return subprocess.call([sys.executable, str(ROOT / "tools/bridge.py"), *sys.argv[1:]], cwd=ROOT)
        finally:
            if backend is not None:
                backend.terminate()
                backend.wait(timeout=5)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
