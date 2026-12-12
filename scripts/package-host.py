r"""Build the portable x64 desktop directory using the local toolchain. Run with D:\anaconda\python.exe."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
from zipfile import ZipFile, ZIP_DEFLATED, ZIP_STORED

import pefile
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build-host"
PET = ROOT.parent.parent / "桌宠制作"
TTS = ROOT.parent.parent / "YuesheFeiTTS"
QT = Path(os.environ.get("QT_ROOT", "D:/anaconda/Library"))
SPEECH = Path(os.getenv("YUESHEFEI_TTS_PYTHON", "D:/anaconda/envs/yueshefei-sbv2/python.exe")).parent
VENV = ROOT / ".venv"
HOST = Path(
    next(
        line.split(" = ", 1)[1]
        for line in (VENV / "pyvenv.cfg").read_text().splitlines()
        if line.startswith("home = ")
    )
)
VS = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/2019/BuildTools/VC"
CRT = sorted((VS / "Redist/MSVC").glob("*/x64/Microsoft.VC142.CRT"))[-1]
NAME = "LyricsScreen-1.0.0-win-x64"


def copy(src, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    if src.is_dir():
        shutil.copytree(
            src,
            dest,
            ignore=shutil.ignore_patterns(
                "__pycache__", "*.pyc", "tests", "test", "direct_url.json", "RECORD", "INSTALLER", "*.pdb"
            ),
        )
    else:
        shutil.copyfile(src, dest)


def files(src, dest, names):
    for name in names.split():
        copy(src / name, dest / name)


def imports(file):
    with pefile.PE(str(file), fast_load=True) as pe:
        pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
        return [item.dll.decode("ascii") for item in getattr(pe, "DIRECTORY_ENTRY_IMPORT", [])]


def dependencies(dest, locations):
    pending = [p for p in dest.rglob("*") if p.suffix.lower() in {".exe", ".dll", ".pyd"}]
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        visited.add(path)
        for name in imports(path):
            if (
                name.lower().startswith(("api-ms-", "ext-ms-"))
                or (path.parent / name).exists()
                or (dest / name).exists()
            ):
                continue
            if any(p.name.lower() == name.lower() for p in dest.glob("Lib/site-packages/numpy.libs/*.dll")):
                continue
            if (
                not name.lower().startswith(("vcruntime", "msvcp", "concrt"))
                and (Path(os.environ["SystemRoot"]) / "System32" / name).exists()
            ):
                continue
            src = next((d / name for d in locations if (d / name).is_file()), None)
            if src is None:
                raise RuntimeError(f"{path.name} needs {name}")
            copy(src, dest / name)
            pending.append(dest / name)


def interpreter(dest, base, version, site, packages, paths):
    files(base, dest, f"python.exe python3.dll python{version}.dll")
    if version == "311":
        files(base, dest, "pythonw.exe LICENSE.txt")
        for p in base.glob("*.pyd"):
            copy(p, dest / p.name)
    else:
        files(base, dest, "LICENSE_PYTHON.txt")
        files(
            base / "DLLs",
            dest,
            "unicodedata.pyd _decimal.pyd _bz2.pyd _lzma.pyd _ctypes.pyd _socket.pyd select.pyd",
        )
    # Standard library only. No Conda environment, registry or user site packages.
    ignored = {
        "ensurepip",
        "turtledemo",
        "idlelib",
        "tkinter",
        "venv",
        "site-packages",
        "test",
        "tests",
        "__pycache__",
    }
    for current, dirs, scripts in os.walk(base / "Lib"):
        dirs[:] = [d for d in dirs if d not in ignored]
        for name in scripts:
            if name.endswith(".py") or (version == "311" and name.endswith(".pyc")):
                script = Path(current) / name
                copy(script, dest / script.relative_to(base))
    lib = dest / "Lib/site-packages"
    files(site, lib, packages)
    aliases = (
        ["typing_extensions", "pillow", "pywin32_ctypes"] if version == "311" else ["pyopenjtalk", "docopt"]
    )
    for info in site.glob("*.dist-info"):
        package = info.name.split("-")[0].lower()
        if any(
            package == p.lower() or package.startswith(p.lower() + "_") or package.startswith(p.lower() + ".")
            for p in packages.split() + aliases
        ):
            copy(info, lib / info.name)
    (dest / f"python{version}._pth").write_text(
        ".\nLib\nLib/site-packages\n" + paths + "\n", encoding="ascii"
    )
    dependencies(dest, [CRT, base, base / "Library/bin"])


def build(out):
    if out.exists():
        raise FileExistsError(f"请指定空白的新路径 --output，保留原发布目录 {out}")
    os.chdir(ROOT)
    subprocess.run(["cmd.exe", "/d", "/c", r"scripts\build-host.cmd"], check=True)
    with Image.open(PET / "assets/icon.png") as icon:
        icon.save(
            BUILD / "pet.ico",
            format="ICO",
            sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
        )
    (BUILD / "launcher.rc").write_text(
        '1 ICON "pet.ico"\n1 VERSIONINFO\nFILEVERSION 1,0,0,0\nPRODUCTVERSION 1,0,0,0\n'
        'BEGIN\n BLOCK "StringFileInfo"\n BEGIN\n BLOCK "040904b0"\n BEGIN\n'
        ' VALUE "FileDescription", "LyricsScreen"\n VALUE "ProductVersion", "1.0.0"\n END\n END\nEND\n',
        encoding="ascii",
    )
    (BUILD / "compile-launcher.cmd").write_text(
        f'@call "{VS}/Auxiliary/Build/vcvars64.bat" >nul\n'
        "rc /nologo launcher.rc && cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc ../tools/native/launcher.cpp launcher.res user32.lib /Fe:launcher.exe /link /SUBSYSTEM:WINDOWS\n",
        encoding="ascii",
    )
    subprocess.run(["cmd.exe", "/d", "/c", "compile-launcher.cmd"], cwd=BUILD, check=True)
    out.mkdir(parents=True, exist_ok=False)
    copy(BUILD / "launcher.exe", out / "LyricsScreen.exe")
    bin = out / "bin"
    copy(BUILD / "LyricsScreen.exe", bin / "Assistant.exe")
    (bin / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\n", encoding="ascii")
    files(
        QT / "plugins",
        bin,
        "platforms/qwindows.dll audio/qtaudio_windows.dll audio/qtaudio_wasapi.dll imageformats/qjpeg.dll imageformats/qico.dll",
    )
    dependencies(bin, [CRT, QT / "bin"])
    licenses = out / "licenses"
    gpl = next((QT.parent / "Lib/site-packages").glob("PyGithub-*.dist-info"))
    files(gpl, licenses / "Qt", "COPYING COPYING.LESSER")
    node = Path(subprocess.check_output(["node", "-p", "process.execPath"], text=True).strip())
    copy(node, out / "runtime/node/node.exe")
    copy(node.parent / "LICENSE", licenses / "Node-LICENSE.txt")
    dependencies(out / "runtime/node", [CRT, node.parent])
    interpreter(
        out / "runtime/host",
        HOST,
        "311",
        VENV / "Lib/site-packages",
        "anyio backports certifi h11 httpcore httpx idna importlib_metadata jaraco keyring lazy_importer more_itertools PIL typing_extensions.py websocket win32ctypes winrt zipp",
        "../../tools\n../../resources",
    )
    interpreter(
        out / "runtime/speech",
        SPEECH,
        "310",
        SPEECH / "Lib/site-packages",
        "numpy numpy.libs num2words docopt.py pyopenjtalk/openjtalk.cp310-win_amd64.pyd pyopenjtalk/open_jtalk_dic_utf_8-1.11",
        "../../voice/cpu_lite",
    )
    files(
        ROOT / "tools",
        out / "tools",
        "native_service.py board_artwork.py gui_worker.py run_host.py music_upload.py qrc_import.py bridge.py wire_protocol.py websocket_transport.py",
    )
    files(
        ROOT / "tools/lyrics_host",
        out / "tools/lyrics_host",
        "artwork.py languages.py qq_cache.py server.py decode_qrc.mjs vendor/qrc",
    )
    files(PET, out / "resources", "CHARACTER_CARD.md assets/icon.png assets/character_chibi")
    files(
        PET / "desktop_pet",
        out / "resources/desktop_pet",
        "__init__.py config.py cpu_voice.py database.py debug.py deepseek.py device.py emotions.py persona.py resources.py scheduler.py screen_context.py",
    )
    files(
        TTS / "cpu_lite",
        out / "voice/cpu_lite",
        "voice.exe index.txt model.bin frontend.py g2p.py mora_list.py normalizer.py symbols.py LICENSE README.md voice.cpp cpu.h ops.h encoder.h pack.py",
    )
    files(TTS, out / "voice", "Style-Bert-VITS2/bert/deberta-v2-large-japanese-char-wwm/vocab.txt")
    (out / "使用说明.txt").write_text(
        """月社妃 · 歌词同步助手 1.0.0  |  Windows x64
完整解压到可写目录，双击 LyricsScreen.exe。移动时请保留整个文件夹。
首次使用请查看主窗口的“帮助”。关闭窗口会收进托盘，完全退出请使用托盘菜单。
本机设置、聊天记录和 Windows 凭据不包含在压缩包里。同一 Windows 用户会沿用已保存的配置。
bin 包含 C++ Qt 界面、Qt 动态库和插件。runtime 包含 Python、Node.js 和日语词典。
resources 存放立绘、图标和角色卡。voice 存放独立的日语 CPU 语音引擎及权重。
语音引擎自动检测 CPU 和操作系统支持，依次选择 AVX-512、AVX2 或 SSE2，可在「设置 → 语音」查看当前档位。
本机自用构建，未签名。请保留随附的许可文件。公开分发前需核对模型、素材和第三方组件授权。
""",
        encoding="utf-8",
    )
    (licenses / "components.txt").write_text(
        "Qt 5.15.2 (qt-main, LGPL-3.0-only), dynamically linked\nPython 3.11.2 and 3.10, Node.js, Open JTalk, Style-Bert-VITS2, QRC decoder\nSee runtime, tools/lyrics_host/vendor and voice for notices.\n",
        encoding="utf8",
    )
    print(out, flush=True)


def archive(out):
    path = out.parent / (out.name + ".zip")
    with ZipFile(path, "x", allowZip64=True, compresslevel=2) as zip:
        for item in sorted(out.rglob("*")):
            rel = item.relative_to(out)
            if not item.is_file() or {".cache", "__pycache__"}.intersection(rel.parts):
                continue
            zip.write(
                item,
                item.relative_to(out.parent),
                compress_type=ZIP_STORED if item.name == "model.bin" else ZIP_DEFLATED,
            )
    with ZipFile(path) as z:
        if bad := z.testzip():
            raise RuntimeError(bad)
    print(path, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT / "dist" / NAME)
    parser.add_argument("--zip-only", action="store_true")
    parser.add_argument("--folder-only", action="store_true")
    args = parser.parse_args()
    dest = args.output.resolve()
    if not args.zip_only:
        build(dest)
    if not args.folder_only:
        archive(dest)
