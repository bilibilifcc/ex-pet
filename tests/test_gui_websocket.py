from pathlib import Path
import sys
import unittest
from unittest.mock import patch, MagicMock

sys.path.insert(0, str(Path(__file__).resolve().parent / "reference" / "tools"))
from native_service import Service


class NativeServiceTests(unittest.TestCase):
    def setUp(self):
        self.service = Service.__new__(Service)
        self.service.monitor = MagicMock()
        self.service.device = None
        self.service.address = ""

    @patch("native_service.Output")
    @patch("native_service.send")
    def test_address_normalization_and_disconnect(self, send, output):
        request = dict(cmd="sync", address="192.168.1.80", mode="original", offset=0, connected=True)
        self.service.dispatch(request)
        self.service.monitor.connect_url.assert_called_with("ws://192.168.1.80/ws")
        send.assert_called_with("address", address="ws://192.168.1.80/ws")
        self.service.dispatch(dict(request, connected=False))
        self.service.monitor.connect_url.assert_called_with("")
        output.assert_called_once()

    @patch("native_service.send")
    def test_invalid_address_clears_previous_target(self, send):
        self.service.address = "ws://192.168.1.80/ws"
        with self.assertRaises(ValueError):
            self.service.dispatch(
                dict(cmd="sync", address="COM7", mode="original", offset=0, connected=True)
            )
        self.service.monitor.disconnect_device.assert_called_once()
        self.assertEqual(self.service.address, "")
        send.assert_called_with("invalidAddress")
