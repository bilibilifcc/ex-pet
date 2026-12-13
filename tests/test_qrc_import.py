"""用真实本地 Node 解码器检查导入结果；不连接开发板或启动界面。"""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / "reference" / "tools"))
from qrc_import import convert_qrc, music_stem
from music_upload import collect_files, prepare_files, qrc_target_stem


@unittest.skipUnless(shutil.which("node"), "需要本机已有 Node.js")
class QrcImportTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.source = self.root / "测试歌手 - 测试曲 - 20 - 专辑_qm.qrc"
        self.source.write_text('[0,1000]原(0,500)创(500,500)\n[1000,1000]测试(1000,1000)', encoding="utf-8")

    def tearDown(self):
        self.temp.cleanup()

    def test_exports_board_schema_preserving_words_and_source(self):
        before = self.source.read_bytes()
        destination = convert_qrc(self.source, "自选音乐.mp3", self.root / "out")
        self.assertEqual(destination.name, "自选音乐.json")
        lines = json.loads(destination.read_text(encoding="utf-8"))["lines"]
        self.assertEqual(lines[0]["text"], "原创")
        self.assertEqual(lines[0]["words"][1], {"text": "创", "start": 500, "end": 1000, "duration": 500})
        self.assertEqual(lines[1]["time_ms"], 1000)
        self.assertEqual(before, self.source.read_bytes())

    def test_merges_translation_and_rejects_variant_as_original(self):
        translated = self.source.with_name(self.source.name[:-7] + "_qmts.qrc")
        translated.write_text('[00:00.00]原创翻译\n[00:01.00]测试翻译', encoding="utf-8")
        destination = convert_qrc(self.source, output_root=self.root / "out")
        lines = json.loads(destination.read_text(encoding="utf-8"))["lines"]
        self.assertEqual(lines[1]["translation"], "测试翻译")
        self.assertEqual(lines[0]["words"][0]["start"], 0)
        with self.assertRaisesRegex(ValueError, "原文"):
            convert_qrc(translated, output_root=self.root / "out")

    def test_audio_sidecar_pair_is_named_for_actual_audio(self):
        audio = self.root / "实际文件名.wav"
        audio.write_bytes(b"user audio content")
        sidecar = audio.with_suffix(".qrc")
        sidecar.write_bytes(self.source.read_bytes())
        self.assertEqual(collect_files([audio]), [audio.resolve(), sidecar.resolve()])
        prepared = prepare_files([audio])
        self.assertEqual([p.name for p in prepared], ["实际文件名.wav", "实际文件名.json"])
        self.assertEqual(json.loads(prepared[1].read_text(encoding="utf-8"))["lines"][0]["text"], "原创")

    def test_explicit_qrc_target_overrides_cache_name(self):
        prepared = prepare_files([self.source], {str(self.source): "歌手 - 实际歌曲"})
        self.assertEqual(prepared[0].name, "歌手 - 实际歌曲.json")
        self.assertEqual(qrc_target_stem(self.source, [self.source]), "测试曲")

    def test_corrupt_and_cancelled_conversion_do_not_create_output(self):
        self.source.write_bytes(b"invalid qrc")
        output = self.root / "out"
        with self.assertRaisesRegex(ValueError, "转换失败"):
            convert_qrc(self.source, output_root=output)
        self.assertFalse(output.exists())
        stopped = threading.Event()
        stopped.set()
        with self.assertRaises(InterruptedError):
            prepare_files([self.source], stopped=stopped)

    def test_competing_lyrics_destinations_are_rejected(self):
        existing = self.root / "测试曲.json"
        existing.write_text('{"lines":[]}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "同名"):
            prepare_files([existing, self.source])

    def test_target_cannot_escape_music_directory(self):
        for value in ("../other", "C:\\other", "", ".hidden", "bad/name", "歌" * 100):
            with self.subTest(value=value), self.assertRaises(ValueError):
                music_stem(value)


if __name__ == "__main__":
    unittest.main()
