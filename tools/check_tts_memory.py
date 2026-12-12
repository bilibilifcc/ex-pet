"""Windows desktop + CPU TTS stress test. Run with psutil and pywin32 from lyrics-p4."""

import os, sys
from pathlib import Path

os.chdir(Path(__file__).resolve().parents[1])
if "--child" in sys.argv:
    os.environ.pop("YUESHEFEI_DEVICE", None)
    import tempfile, time

    from unittest.mock import patch

    sys.path.insert(0, str(Path.cwd() / "tools"))
    from PySide6.QtCore import QSettings, QTimer
    import gui, gui_worker
    from lyrics_host import server
    from desktop_pet.device import convert_wav
    from PySide6.QtGui import QFont, QIcon

    app = gui.QApplication([])
    app.setStyle("Fusion")
    app.setFont(QFont("Microsoft YaHei UI", 10))
    app.setWindowIcon(QIcon(str(gui.PET_ROOT / "assets/icon.png")))
    app.setQuitOnLastWindowClosed(False)
    texts = [
        "おかえり。今日も一日、お疲れさま。",
        "ねえ、少し休憩しない？温かいお茶を用意したから、一緒にゆっくりしようよ。",
        "窓の外を見て。雨が上がって、空にきれいな虹が出ているよ。今日は少し遠回りして、駅のそばにある小さな花屋さんまで、一緒に歩いてみない？",
    ]
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        for key in ("USERPROFILE", "LOCALAPPDATA"):
            os.environ[key] = tmp
        os.environ["PYTHON_KEYRING_BACKEND"] = "keyring.backends.null.Keyring"
        settings = QSettings(tmp + "/test.ini", QSettings.Format.IniFormat)
        old = server.start_media
        source = gui_worker.get_source
        with patch("gui.QSettings", return_value=settings), patch(
            "gui_worker.healthy", return_value=False
        ), patch("lyrics_host.server.start_media", lambda port: old(18765)), patch(
            "gui_worker.get_source", lambda url: source("http://127.0.0.1:18765")
        ):
            w = gui.Window()
            w.pet = gui.Companion(w)
            w.show()
            dlg = gui.AssistantSettings(w.pet.settings_store, w.pet.settings, w)
            dlg.show()
            w.open_pet(chat=True)
            tts = w.pet.tts
            assert tts.engine and tts.available and not w.pet.device
            print("READY", os.getpid(), tts.engine, flush=True)
            tts.remote_output = "--board" in sys.argv
            times = []

            def say():
                times.append(time.perf_counter())
                tts.say(
                    (texts[2] * 3 if len(times) == 4 else texts[len(times) - 1]),
                    volume=0,
                )
                tts._worker.completed.connect(lambda path, ms: got(path))

            def got(path):
                print(
                    "RESULT",
                    len(times),
                    round(time.perf_counter() - times[-1], 3),
                    (
                        len(convert_wav(Path(path).read_bytes()))
                        if tts.remote_output
                        else Path(path).stat().st_size
                    ),
                    w.last_snapshot is not None,
                    flush=True,
                )
                if len(times) < 4:
                    QTimer.singleShot(350, say)
                else:
                    QTimer.singleShot(1200, w.request_exit)

            def fail(msg):
                print("FAIL", msg, flush=True)
                w.request_exit()

            tts.failed.connect(fail)
            QTimer.singleShot(1800, say)
            QTimer.singleShot(55000, w.request_exit)
            app.exec()
    sys.exit(0)

import subprocess, psutil, time, win32pdh as pdh, re
from concurrent.futures import ThreadPoolExecutor

env = dict(os.environ, PYTHONUTF8="1")
p = subprocess.Popen(
    [
        r".venv\Scripts\pythonw.exe",
        "-u",
        str(Path(__file__).resolve()),
        "--child",
        *sys.argv[1:],
    ],
    env=env,
    stdout=subprocess.PIPE,
    stderr=subprocess.STDOUT,
)
root = psutil.Process(p.pid)
allpids = {p.pid}
gpu = {}
gpu_peak = 0


def measure_gpu():
    global gpu, gpu_peak
    while p.poll() is None:
        names = pdh.EnumObjectItems(
            None, None, "GPU Process Memory", pdh.PERF_DETAIL_WIZARD, 0
        )[1]
        q = pdh.OpenQuery()
        counters = {}
        gpu = {}
        for n in names:
            m = re.match(r"pid_(\d+)_", n)
            if m and int(m[1]) in allpids:
                counters[n] = pdh.AddCounter(
                    q, r"\GPU Process Memory(" + n + r")\Dedicated Usage"
                )
        if counters:
            pdh.CollectQueryData(q)
            for name, c in counters.items():
                try:
                    gpu[name] = (
                        pdh.GetFormattedCounterValue(c, pdh.PDH_FMT_LARGE)[1] / 1e6
                    )
                except pdh.error:
                    if psutil.pid_exists(int(name.split("_")[1])):
                        raise
            gpu_peak = max(gpu_peak, sum(gpu.values()))
        pdh.CloseQuery(q)
        time.sleep(0.18)


pool = ThreadPoolExecutor(max_workers=2)
gpu_result = pool.submit(measure_gpu)
logs = pool.submit(p.stdout.read)
start = time.perf_counter()
peak = 0
stats = {}
maxima = {}
while p.poll() is None:
    try:
        tree = [root] + root.children(recursive=True)
        values = []
        for x in tree:
            allpids.add(x.pid)
            info = x.memory_info()
            maxima[x.pid] = (x.name(), round(info.peak_wset / 1e6, 2))
            values.append((x.pid, x.name(), round(info.rss / 1e6, 2)))
        t = round(time.perf_counter() - start, 1)
        mem = sum(x[2] for x in values)
        if mem > peak:
            peak = mem
        phase = "idle" if len(tree) <= 2 else values[-1][1]
        if mem > stats.get(phase, (0,))[0]:
            stats[phase] = (mem, t, values)
    except (psutil.Error, ProcessLookupError):
        pass
    time.sleep(0.01)

gpu_result.result()
pool.shutdown()
output = logs.result().decode("utf8", errors="replace")
print(output)
print(
    "Peak RSS (MB)",
    round(peak, 2),
    "dedicated GPU (MB)",
    gpu_peak,
    stats,
    "process peaks",
    maxima,
)
if p.returncode or output.count("RESULT ") != 4 or "FAIL " in output:
    raise SystemExit("Incomplete run")
if peak + gpu_peak >= 200:
    raise SystemExit("Over budget")
