from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from PySide6.QtCore import QSettings
from PySide6.QtWidgets import QApplication
from gui import Window


class GuiWebSocketTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def test_old_serial_settings_do_not_connect_and_new_url_is_saved(self):
        with tempfile.TemporaryDirectory() as folder:
            settings = QSettings(str(Path(folder) / "settings.ini"), QSettings.Format.IniFormat)
            settings.setValue("port", "COM7")
            settings.setValue("auto_connect", True)
            worker = MagicMock()
            worker.isRunning.return_value = False
            with patch("gui.QSettings", return_value=settings), patch("gui.SyncWorker", return_value=worker):
                window = Window()
                self.app.processEvents()
                self.assertEqual(window.address.text(), "")
                worker.connect_url.assert_not_called()
                window.address.setText("192.168.1.80")
                window.toggle_connection()
                self.assertEqual(settings.value("websocket_url"), "ws://192.168.1.80/ws")
                worker.connect_url.assert_called_once_with("ws://192.168.1.80/ws")
                self.assertFalse(window.address.isEnabled())
                window.toggle_connection()
                worker.disconnect_device.assert_called_once()
                self.assertTrue(window.address.isEnabled())
                window.close()

    def test_invalid_address_stays_disconnected(self):
        with tempfile.TemporaryDirectory() as folder:
            settings = QSettings(str(Path(folder) / "settings.ini"), QSettings.Format.IniFormat)
            worker = MagicMock()
            worker.isRunning.return_value = False
            with patch("gui.QSettings", return_value=settings), patch("gui.SyncWorker", return_value=worker):
                window = Window()
                window.address.setText("COM7")
                window.toggle_connection()
                self.assertFalse(window.want_connection)
                worker.connect_url.assert_not_called()
                self.assertIn("IP", window.status_label.text())
                window.close()
