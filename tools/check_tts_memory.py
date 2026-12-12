"""Windows desktop + CPU TTS stress test. Run with psutil and pywin32 from lyrics-p4."""

import os, sys
from pathlib import Path

os.chdir(Path(__file__).resolve().parents[1])
import subprocess, psutil, time, win32pdh as pdh, re
from concurrent.futures import ThreadPoolExecutor

env = dict(os.environ, PYTHONUTF8="1")
if len(sys.argv) == 2:
    bundle = Path(sys.argv[1]).resolve()
    executable = bundle / "LyricsScreen.exe"
    # A portable build must not discover Qt, Node, Conda or Python on the developer PATH.
    system = Path(os.environ["SystemRoot"])
    env["PATH"] = os.pathsep.join([str(system / "System32"), str(system)])
    for key in ("PYTHONHOME", "PYTHONPATH", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM"):
        env.pop(key, None)
else:
    bundle = Path.cwd()
    executable = bundle / "build-host/LyricsScreen.exe"
    qt = Path(os.getenv("QT_ROOT", "D:/anaconda/Library"))
    env["PATH"] = str(qt / "bin") + os.pathsep + env["PATH"]
    env["QT_PLUGIN_PATH"] = str(qt / "plugins")
    env["QT_QPA_PLATFORM"] = "windows:fontengine=gdi"
p = subprocess.Popen(
    [str(executable), "--self-test"],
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
        names = pdh.EnumObjectItems(None, None, "GPU Process Memory", pdh.PERF_DETAIL_WIZARD, 0)[1]
        q = pdh.OpenQuery()
        counters = {}
        gpu = {}
        for n in names:
            m = re.match(r"pid_(\d+)_", n)
            if m and int(m[1]) in allpids:
                counters[n] = pdh.AddCounter(q, r"\GPU Process Memory(" + n + r")\Dedicated Usage")
        if counters:
            pdh.CollectQueryData(q)
            for name, c in counters.items():
                try:
                    gpu[name] = pdh.GetFormattedCounterValue(c, pdh.PDH_FMT_LARGE)[1] / 1e6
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
print(output, p.returncode)
report = (bundle / ".cache/native-result.txt").read_text("utf8")
print(report)
print(
    "Peak RSS (MB)",
    round(peak, 2),
    "dedicated GPU (MB)",
    gpu_peak,
    stats,
    "process peaks",
    maxima,
)
if p.returncode or report.count("synthesized") != 4 or "error" in report:
    raise SystemExit("Incomplete run")
if peak + gpu_peak >= 200:
    raise SystemExit("Over budget")
