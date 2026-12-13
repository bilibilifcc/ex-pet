import sys
import unittest
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "reference" / "tools"))
from gui_worker import SyncWorker
from native_service import preview
from lyrics_host.languages import project_lyrics


class OffsetTests(unittest.TestCase):
    @patch("native_service.send")
    def test_preview_offset_and_limits(self, send):
        worker = SyncWorker()
        track = {"position_ms": 900}
        lines = [{"time_ms": t, "text": str(t)} for t in (0, 1000, 2000)]
        for value, limit, expected in [
            (0, 0, "0"),
            (100, 100, "1000"),
            (70000, 60000, ""),
            (-70000, -60000, ""),
        ]:
            worker.set_offset_ms(value)
            self.assertEqual(worker.offset_ms, limit)
            preview(
                {
                    "preview_state": {
                        "track": track,
                        "offset_ms": worker.offset_ms,
                        "lyrics": {"lines": lines, "bilingual": False},
                    }
                }
            )
            self.assertEqual(send.call_args.kwargs["lines"][2], "2000" if value == 70000 else expected)
        self.assertEqual(track["position_ms"], 900)

    @patch("native_service.send")
    def test_language_selection(self, send):
        raw = {"lines": [{"time_ms": 1000, "text": "外语原文", "translation": "中文翻译", "words": []}]}
        for mode, expected in [
            ("original", "外语原文"),
            ("chinese", "中文翻译"),
            ("both", "中文翻译\n外语原文"),
        ]:
            preview(
                {
                    "preview_state": {
                        "track": {"position_ms": 1500},
                        "offset_ms": 0,
                        "lyrics": project_lyrics(raw, mode),
                    }
                }
            )
            self.assertEqual(send.call_args.kwargs["lines"][2], expected)
