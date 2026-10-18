from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from PySide6.QtCore import QSettings
from PySide6.QtWidgets import QApplication
from bridge import compact_state
from gui import Window


class OffsetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def test_controls_preview_limits_and_restart(self):
        with tempfile.TemporaryDirectory() as folder:
            settings = QSettings(str(Path(folder) / "settings.ini"), QSettings.Format.IniFormat)
            worker = MagicMock()
            worker.isRunning.return_value = False
            with patch("gui.QSettings", return_value=settings), patch("gui.SyncWorker", return_value=worker):
                window = Window()
                source = {"offset_ms": 0, "track": {"title": "测试", "position_ms": 900},
                          "lyrics": {"lines": [{"time_ms": t, "text": str(t), "words": []}
                                               for t in (0, 1000, 2000)]}}
                state = compact_state(source)
                window.update_state({"state": state, "source": source})
                self.assertEqual(window.lyrics[2].text(), "0")
                window.advance_button.click()
                self.assertEqual(window.offset_ms, 100)
                self.assertEqual(window.lyrics[2].text(), "1000")
                worker.set_offset_ms.assert_called_with(100)
                window.delay_button.click()
                self.assertEqual(window.offset_ms, 0)
                self.assertEqual(window.lyrics[2].text(), "0")
                window.delay_button.click()
                self.assertEqual(window.offset_label.text(), "滞后 0.1 秒")
                window.reset_offset_button.click()
                self.assertEqual(window.offset_label.text(), "未偏移")
                window.offset_step.setCurrentIndex(1)
                window.advance_button.click()
                self.assertEqual(window.offset_ms, 500)
                self.assertEqual(settings.value("offset_ms", type=int), 500)
                second = Window()
                self.assertEqual(second.offset_ms, 500)
                second.close()
                window.set_offset(70000)
                self.assertEqual(window.offset_ms, 60000)
                self.assertFalse(window.advance_button.isEnabled())
                window.set_offset(-70000)
                self.assertEqual(window.offset_ms, -60000)
                self.assertFalse(window.delay_button.isEnabled())
                # 调整不改写原始时间轴和媒体进度。
                self.assertEqual(state["offset_ms"], 0)
                self.assertEqual(state["track"]["position_ms"], 900)
                window.close()

    def test_language_selection_updates_preview_and_persists(self):
        with tempfile.TemporaryDirectory() as folder:
            settings = QSettings(str(Path(folder) / "settings.ini"), QSettings.Format.IniFormat)
            worker = MagicMock()
            worker.isRunning.return_value = False
            with patch("gui.QSettings", return_value=settings), patch("gui.SyncWorker", return_value=worker):
                window = Window()
                source = {"track": {"title": "测试", "position_ms": 1500}, "lyrics": {"lines": [
                    {"time_ms": 1000, "text": "外语原文", "translation": "中文翻译", "words": []}]}}
                window.update_state({"state": compact_state(source), "source": source})
                for mode, expected in [("original", "外语原文"), ("chinese", "中文翻译"),
                                       ("both", "中文翻译")]:
                    window.language_mode.setCurrentIndex(window.language_mode.findData(mode))
                    self.assertEqual(window.lyrics[2].text(), expected)
                    self.assertEqual(window.secondary_lyrics[2].text(), "外语原文" if mode == "both" else "")
                    if mode == "both":
                        row_layout = window.lyric_rows[2].layout()
                        self.assertLess(row_layout.indexOf(window.secondary_lyrics[2]), row_layout.indexOf(window.lyrics[2]))
                        self.assertIn("24px", window.lyrics[2].styleSheet())
                        self.assertIn("16px", window.secondary_lyrics[2].styleSheet())
                    worker.set_language_mode.assert_called_with(mode)
                second = Window()
                self.assertEqual(second.language_mode.currentData(), "both")
                second.close()
                window.close()


if __name__ == "__main__":
    unittest.main()
