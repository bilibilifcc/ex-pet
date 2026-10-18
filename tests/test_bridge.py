import copy
import json
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from wire_protocol import Decoder, encode, MAX_PAYLOAD
from bridge import Link, compact_state, timeline_id


class BoardPort:
    def __init__(self):
        self.id = ""
        self.messages = []
        self.response = b""

    def write(self, data):
        message = Decoder().feed(data)[0]
        self.messages.append(message)
        if message["type"] == "timeline":
            self.id = message["id"]
        ok = message["type"] != "sync" or message["id"] == self.id
        self.response += encode({"v": 1, "service": "LyricsP4", "seq": message["seq"], "ok": ok, "id": self.id,
                                 "fonts_ready": True, "error": "" if ok else "need_timeline"})
        return len(data)

    def read(self, size):
        result, self.response = self.response[:size], self.response[size:]
        return result


class BridgeTests(unittest.TestCase):
    def state(self):
        return compact_state({"track": {"title": "测试曲", "artist": "歌手", "status": "playing", "position_ms": 1400, "duration_ms": 10000},
                              "lyrics": {"lines": [{"time_ms": 1000, "text": "逐字", "words": [
                                  {"text": "逐", "start": 1000, "duration": 400}, {"text": "字", "start": 1400, "end": 1800}]}]}})

    def test_unicode_chunks_crc_recovery(self):
        original = {"text": "逐字歌词"}
        frame = encode(original)
        self.assertEqual(struct.unpack_from("<I", frame, 4)[0], len(frame) - 12)
        decoder = Decoder()
        messages = []
        for byte in frame:
            messages.extend(decoder.feed(bytes([byte])))
        self.assertEqual(messages, [original])
        corrupt = bytearray(frame)
        corrupt[-1] ^= 1
        self.assertEqual(decoder.feed(corrupt + frame), [original])

    def test_oversized_and_garbage(self):
        decoder = Decoder()
        self.assertEqual(decoder.feed(b"noiseLYR1" + struct.pack("<II", MAX_PAYLOAD + 1, 0) + encode({"ok": True})), [{"ok": True}])
        with self.assertRaises(ValueError):
            encode({"x": "x" * MAX_PAYLOAD})

    def test_timeline_only_changes_for_lyrics_or_track(self):
        state = self.state()
        changed = copy.deepcopy(state)
        changed["track"]["position_ms"] += 500
        self.assertEqual(timeline_id(state), timeline_id(changed))
        changed["lyrics"]["lines"][0]["words"][0]["end"] += 100
        self.assertNotEqual(timeline_id(state), timeline_id(changed))

    def test_ack_sync_pause_seek_and_reset(self):
        board = BoardPort()
        link = Link(board)
        state = self.state()
        link.sync(state)
        state["track"].update(status="paused", position_ms=200)
        link.sync(state)
        self.assertEqual([message["type"] for message in board.messages], ["timeline", "sync"])
        self.assertNotIn("lyrics", board.messages[-1]["state"])
        self.assertEqual(board.messages[-1]["state"]["track"]["position_ms"], 200)
        board.id = ""
        with self.assertRaisesRegex(ValueError, "need_timeline"):
            link.sync(state)
        link.sync(state)
        self.assertEqual(board.messages[-1]["type"], "timeline")

    def test_empty_state_and_word_duration(self):
        state = self.state()
        self.assertEqual(state["lyrics"]["lines"][0]["words"][0]["end"], 1400)
        self.assertEqual(state["track"]["rate"], 1)
        self.assertEqual(compact_state({})["lyrics"]["lines"], [])


if __name__ == "__main__":
    unittest.main()
