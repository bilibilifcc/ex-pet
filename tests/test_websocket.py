"""真实本地 TCP/WebSocket 握手与歌词协议端到端回归。"""
from contextlib import contextmanager
from pathlib import Path
import sys
import threading
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from websockets.sync.server import serve
from bridge import Link, BoardBusy, compact_state
from websocket_transport import WebSocketPort, normalize_url, MAX_FRAME
from wire_protocol import Decoder, encode
from test_board_artwork import Port, fixture
from board_artwork import prepare


@contextmanager
def loopback(handler):
    with serve(handler, "127.0.0.1", 0, max_size=MAX_FRAME, ping_interval=None) as server:
        port = server.socket.getsockname()[1]
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"ws://127.0.0.1:{port}/ws"
        finally:
            server.shutdown()
            thread.join(3)
            if thread.is_alive():
                raise AssertionError("测试 WebSocket 服务未退出")


class WebSocketTests(unittest.TestCase):
    def test_address_validation(self):
        self.assertEqual(normalize_url("192.168.1.8"), "ws://192.168.1.8/ws")
        self.assertEqual(normalize_url("ws://host:8080/"), "ws://host:8080/ws")
        self.assertEqual(normalize_url("wss://host/ws"), "wss://host/ws")
        for value in ("", "COM7", "http://host/ws", "ws://host/health", "ws://a:b@host/ws", "ws://host/ws#x"):
            with self.subTest(value=value):
                with self.assertRaises(ValueError):
                    normalize_url(value)

    def test_large_timeline_cover_fragmented_reply_and_reconnect(self):
        lengths, devices, failures = [], [], []
        def handle(socket):
            device = Port()
            devices.append(device)
            try:
                for frame in socket:
                    assert isinstance(frame, bytes)
                    lengths.append(len(frame))
                    device.write(frame)
                    # 测试标准 WebSocket 分片响应，客户端应先重组再解码 LYR1。
                    response = device.read(MAX_FRAME)
                    socket.send([response[:7], response[7:]])
            except Exception as error:
                failures.append(error)
        state = compact_state({"track": {"title": "俄语与中文", "artist": "测试", "status": "playing"},
            "lyrics": {"lines": [{"time_ms": i * 200, "text": "Привет，世界" * 7, "words": []} for i in range(800)]}})
        with loopback(handle) as url:
            with WebSocketPort(url) as connection:
                link = Link(connection)
                self.assertTrue(link.exchange({"type": "hello"})["ok"])
                link.sync(state)
                self.assertGreater(lengths[-1], 16384)
                self.assertLess(lengths[-1], MAX_FRAME)
                link.sync(state)
                self.assertEqual(devices[0].messages[-1]["type"], "sync")
                asset = prepare(fixture())
                self.assertEqual(link.sync_artwork(asset)["artwork_id"], asset["id"])
                self.assertEqual(bytes(devices[0].data), asset["data"])
                count = len(lengths)
                self.assertIsNone(link.sync_artwork(asset))
                self.assertEqual(len(lengths), count)
            with WebSocketPort(url) as connection:
                link = Link(connection)
                link.sync(state)
                self.assertEqual(devices[-1].messages[0]["type"], "timeline")
        self.assertFalse(failures)

    def test_busy_keeps_connection_and_timeline(self):
        def handle(socket):
            decoder = Decoder()
            for frame in socket:
                for request in decoder.feed(frame):
                    socket.send(encode({"service": "LyricsP4", "seq": request["seq"], "ok": False, "error": "ui_busy"}))
        with loopback(handle) as url, WebSocketPort(url) as connection:
            link = Link(connection)
            link.acknowledged_id = "confirmed"
            with self.assertRaises(BoardBusy):
                link.exchange({"type": "sync"})
            self.assertEqual(link.acknowledged_id, "confirmed")
            self.assertIsNotNone(connection.socket)

    def test_closed_or_text_response_is_rejected(self):
        for response in (None, "invalid"):
            def handle(socket):
                socket.recv()
                if response is not None:
                    socket.send(response)
            with self.subTest(response=response), loopback(handle) as url, WebSocketPort(url) as connection:
                with self.assertRaises(OSError):
                    Link(connection).exchange({"type": "hello"})

    def test_connection_failure_and_oversize_send(self):
        with loopback(lambda socket: socket.recv()) as url:
            connection = WebSocketPort(url)
            with connection:
                with self.assertRaises(ValueError):
                    connection.send_frame(b"x" * (MAX_FRAME + 1))
                connection.send_frame(encode({"type": "hello"}))
        with self.assertRaises(OSError):
            WebSocketPort(url).open()

    def test_oversize_response_is_rejected(self):
        def handle(socket):
            socket.recv()
            socket.send(b"x" * (MAX_FRAME + 1))
        with loopback(handle) as url, WebSocketPort(url) as connection:
            with self.assertRaises(ValueError):
                Link(connection).exchange({"type": "hello"})

    def test_gui_worker_uses_real_websocket(self):
        from PySide6.QtCore import QCoreApplication
        from gui_worker import SyncWorker
        app = QCoreApplication.instance() or QCoreApplication([])
        received = []
        def handle(socket):
            decoder = Decoder()
            for frame in socket:
                for request in decoder.feed(frame):
                    received.append(request)
                    socket.send(encode({"v": 1, "seq": request["seq"], "service": "LyricsP4",
                        "ok": True, "fonts_ready": True, "id": request.get("id", "")}))
        with loopback(handle) as url, patch("gui_worker.BackendService.ensure"), \
                patch("gui_worker.BackendService.close"), patch("gui_worker.sync_preview_settings"), \
                patch("gui_worker.get_source", return_value={"track": {"title": "测试"}, "lyrics": {"lines": []}}):
            worker = SyncWorker()
            worker.connect_url(url)
            worker.start()
            try:
                deadline = time.monotonic() + 3
                while not any(item["type"] == "sync" for item in received) and time.monotonic() < deadline:
                    app.processEvents()
                    time.sleep(.02)
                self.assertIn("timeline", [item["type"] for item in received])
                self.assertIn("sync", [item["type"] for item in received])
            finally:
                worker.stop()
                self.assertTrue(worker.wait(3500))
