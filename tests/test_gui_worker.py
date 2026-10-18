import json
from pathlib import Path
import sys
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from PySide6.QtCore import QCoreApplication
from gui_worker import BackendService, SyncWorker
from wire_protocol import Decoder, encode


class Device:
    def __init__(self, fonts=True):
        self.fonts = fonts
        self.response = b""
        self.messages = []
        self.closed = False

    def open(self):
        self.closed = False

    def close(self):
        self.closed = True

    def write(self, frame):
        request = Decoder().feed(frame)[0]
        self.messages.append(request)
        self.response += encode({"service": "LyricsP4", "seq": request["seq"], "ok": True,
                                 "fonts_ready": self.fonts, "sd_usb_ready": True, "id": request.get("id", "")})
        return len(frame)

    def read(self, count):
        result, self.response = self.response[:count], self.response[count:]
        return result


class GuiWorkerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QCoreApplication.instance() or QCoreApplication([])

    def wait_for(self, condition, seconds=3):
        deadline = time.monotonic() + seconds
        while not condition() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.005)
        self.assertTrue(condition(), "后台状态未在期限内到达")

    def run_worker(self, fonts):
        device = Device(fonts)
        worker = SyncWorker()
        statuses = []
        snapshots = []
        worker.connection_changed.connect(lambda code, message: statuses.append(code))
        worker.snapshot.connect(snapshots.append)
        with patch("gui_worker.BackendService.ensure"), patch("gui_worker.BackendService.close") as cleanup, \
             patch("gui_worker.list_ports.comports", return_value=[]), \
             patch("gui_worker.serial.Serial", return_value=device), \
             patch("gui_worker.get_source", return_value={"schema_version": 1, "track": {"title": "测试", "status": "playing"}, "lyrics": {"lines": []}}):
            try:
                worker.connect_port("COM_TEST")
                worker.start()
                self.wait_for(lambda: ("connected" if fonts else "fonts") in statuses)
                if fonts:
                    self.wait_for(lambda: any(item.get("board") for item in snapshots))
                    self.assertIn("timeline", [message["type"] for message in device.messages])
                    self.assertTrue(snapshots[-1]["board"]["fonts_ready"])
                else:
                    self.assertNotIn("timeline", [message["type"] for message in device.messages])
                worker.disconnect_port()
                self.wait_for(lambda: device.closed)
            finally:
                worker.stop()
                self.assertTrue(worker.wait(3000), "关闭时未停止后台线程")
            cleanup.assert_called_once()

    def test_connect_sync_disconnect_cleanup(self):
        self.run_worker(True)

    def test_missing_fonts_never_sends_timeline(self):
        self.run_worker(False)

    def test_existing_media_service_is_reused(self):
        service = BackendService()
        with patch("gui_worker.healthy", return_value=True), patch("gui_worker.subprocess.Popen") as create:
            import threading
            service.ensure(threading.Event())
            service.close()
            create.assert_not_called()


if __name__ == "__main__":
    unittest.main()
