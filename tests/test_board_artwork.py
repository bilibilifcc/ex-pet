import base64
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent / "reference" / "tools"))
from PIL import Image
from board_artwork import ArtworkCache, TOTAL_BYTES, prepare
from bridge import Link, compact_state
from wire_protocol import Decoder, encode


def fixture(color="red"):
    stream = io.BytesIO()
    Image.new("RGB", (400, 300), color).save(stream, format="PNG")
    return stream.getvalue()


class Port:
    def __init__(self):
        self.messages, self.response, self.data, self.identity = [], b"", bytearray(), ""
        self.media_id = ""
        self.decoder = Decoder()

    def write(self, frame):
        messages = self.decoder.feed(frame)
        if not messages:
            return len(frame)
        request = messages[0]
        self.messages.append(request)
        kind = request["type"]
        if kind == "art_begin":
            self.begin = request
            self.data = bytearray()
        if kind == "art_chunk":
            assert request["offset"] == len(self.data)
            self.data.extend(base64.b64decode(request["data"], validate=True))
        if kind == "art_commit":
            assert len(self.data) == self.begin["bytes"] == TOTAL_BYTES
            assert zlib.crc32(self.data) == self.begin["crc"]
            self.identity = self.begin["id"]
        if kind == "timeline":
            media = request["state"]["track"]["media_id"]
            if media != self.media_id:
                self.identity = ""
            self.media_id = media
        if kind == "art_clear":
            self.identity = ""
        self.response += encode({"service": "LyricsP4", "seq": request["seq"], "ok": True,
                                 "artwork_capability": "artwork_rgb565_v1", "artwork_id": self.identity})
        return len(frame)

    def read(self, size):
        result, self.response = self.response[:size], self.response[size:]
        return result


class ArtworkTests(unittest.TestCase):
    def test_dimensions_byte_order_palette_and_cache_identity(self):
        red = prepare(fixture())
        self.assertEqual(len(red["data"]), TOTAL_BYTES)
        self.assertEqual(struct.unpack_from("<H", red["data"])[0], 0xf800)
        self.assertEqual(red["dominant"], 0xff0000)
        accent = red["accent"]
        self.assertGreaterEqual((accent >> 16) * .2126 + ((accent >> 8) & 255) * .7152 + (accent & 255) * .0722, 175)
        self.assertEqual(red["id"], prepare(fixture())["id"])
        self.assertNotEqual(red["id"], prepare(fixture("blue"))["id"])

    def test_invalid_source_and_stale_cover_clear(self):
        with self.assertRaises(OSError):
            prepare(b"bad image")
        with self.assertRaises(ValueError):
            prepare(b"x" * (4 * 1024 * 1024 + 1))
        cache = ArtworkCache()
        cache.source_id, cache.asset = "a" * 64, {"id": "old"}
        self.assertIsNone(cache.get({}, "http://localhost"))
        with patch("board_artwork.urllib.request.urlopen", side_effect=OSError) as fetch:
            source = {"artwork": {"available": True, "id": "a" * 64}}
            self.assertIsNone(cache.get(source, "http://localhost"))
            self.assertIsNone(cache.get(source, "http://localhost"))
            self.assertEqual(fetch.call_count, 1)

    def test_chunk_upload_dedup_track_switch_and_clear(self):
        port = Port()
        link = Link(port)
        link.exchange({"type": "hello"})
        state = compact_state({"track": {"title": "A"}})
        link.sync(state)
        asset = prepare(fixture())
        link.sync_artwork(asset)
        self.assertEqual(port.identity, asset["id"])
        count = len(port.messages)
        link.sync_artwork(asset)
        self.assertEqual(len(port.messages), count)
        state = compact_state({"track": {"title": "B"}})
        link.sync(state)
        link.sync_artwork(asset)
        self.assertEqual(port.identity, asset["id"])
        link.sync_artwork(None)
        self.assertEqual(port.identity, "")
        link.artwork_capable = False
        count = len(port.messages)
        link.sync_artwork(asset)
        self.assertEqual(len(port.messages), count)

    def test_language_switch_keeps_acknowledged_cover(self):
        port = Port()
        link = Link(port)
        state = compact_state({"track": {"title": "A"}})
        link.sync(state)
        asset = prepare(fixture())
        link.sync_artwork(asset)
        before = sum(message["type"] == "art_begin" for message in port.messages)
        for mode in ("both", "chinese", "original"):
            state["lyrics"].update(display_mode=mode, bilingual=mode == "both")
            reply = link.sync(state)
            self.assertEqual(reply["artwork_id"], asset["id"])
            self.assertIsNone(link.sync_artwork(asset))
        self.assertEqual(sum(message["type"] == "art_begin" for message in port.messages), before)


if __name__ == "__main__":
    unittest.main()
