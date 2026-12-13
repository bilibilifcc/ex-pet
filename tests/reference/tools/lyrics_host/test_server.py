"""歌词时间轴、异步切歌和本地 API 的离线回归测试。"""
import json
import threading
import time
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from unittest.mock import patch

from server import Bridge, make_handler, match_score, parse_lrc


class TimelineTests(unittest.TestCase):
    def test_multiple_stamps_fraction_offset_and_empty_line(self):
        rows = parse_lrc("[offset:-50]\n[00:01.2][01:02.345]第一行\n[00:03.04]\n[ar:歌手]")
        self.assertEqual(rows, [{"time_ms": 1150, "text": "第一行"}, {"time_ms": 2990, "text": ""}, {"time_ms": 62295, "text": "第一行"}])

    def test_invalid_seconds_not_a_timestamp(self):
        self.assertEqual(parse_lrc("[00:99.00]错误\n普通文本"), [])

    def test_title_artist_duration_matching(self):
        track = {"title": "Song", "artist": "Artist", "duration_ms": 180000}
        self.assertEqual(match_score(track, {"trackName": "Song", "artistName": "Artist", "duration": 180}), 1)
        self.assertLess(match_score(track, {"trackName": "Other", "artistName": "Someone", "duration": 220}), 0.83)

    def test_pause_seek_boundary_and_offset(self):
        bridge = Bridge()
        bridge.track = {"title": "测试", "status": "paused", "duration_ms": 20000, "position_ms": 1500}
        bridge.command("/api/lyrics/import", {"lrc": "[00:01]一\n[00:02]二\n[00:03]三"})
        self.assertEqual(bridge.snapshot()["lyrics"]["current"], "一")
        bridge.track["position_ms"] = 3000
        self.assertEqual(bridge.snapshot()["lyrics"]["current"], "三")
        bridge.track["position_ms"] = 0
        self.assertEqual(bridge.snapshot()["lyrics"]["current_index"], -1)
        bridge.command("/api/offset", {"offset_ms": 2000})
        self.assertEqual(bridge.snapshot()["lyrics"]["current"], "二")

    def test_playing_interpolates_pause_does_not(self):
        bridge = Bridge()
        bridge.track = {"status": "playing", "position_ms": 1000, "sampled_at": time.monotonic() - 2, "duration_ms": 10000, "rate": 1}
        self.assertGreaterEqual(bridge.snapshot()["track"]["position_ms"], 3000)
        bridge.track["status"] = "paused"
        self.assertEqual(bridge.snapshot()["track"]["position_ms"], 1000)

    def test_late_lookup_cannot_overwrite_next_song(self):
        bridge = Bridge()
        entered, release = threading.Event(), threading.Event()
        def slow_search(*_):
            entered.set()
            release.wait(2)
            return [{"trackName": "A", "artistName": "B", "duration": 10, "syncedLyrics": "[00:00]旧歌词"}]
        with patch("server.QQMusicCache.search", side_effect=slow_search):
            bridge.update_track({"session_id": "x", "title": "A", "artist": "B", "duration_ms": 10000}, [])
            self.assertTrue(entered.wait(1))
            bridge.update_track({}, [])
            release.set()
            time.sleep(0.05)
        self.assertEqual(bridge.snapshot()["lyrics"]["lines"], [])

    def test_no_artist_does_not_search_video_title(self):
        bridge = Bridge()
        with patch("server.QQMusicCache.search") as lookup:
            bridge.update_track({"title": "视频标题", "artist": ""}, [])
            lookup.assert_not_called()
        self.assertIn("手动搜索", bridge.snapshot()["lyrics"]["message"])

    def test_demo_explicitly_labelled_and_return_live_clears(self):
        bridge = Bridge()
        bridge.command("/api/demo", {"enabled": True})
        self.assertEqual(bridge.snapshot()["mode"], "demo")
        self.assertIn("非真实播放", bridge.snapshot()["lyrics"]["source"])
        bridge.command("/api/demo", {"enabled": False})
        self.assertEqual(bridge.snapshot()["track"], {})
        self.assertEqual(bridge.snapshot()["lyrics"]["lines"], [])


class ApiTests(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(self.bridge))
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base = f"http://127.0.0.1:{self.server.server_port}"

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def post(self, path, body):
        request = urllib.request.Request(self.base + path, json.dumps(body).encode(), {"Content-Type": "application/json"})
        return urllib.request.urlopen(request)

    def test_health_and_state_utf8(self):
        self.bridge.command("/api/demo", {"enabled": True})
        with urllib.request.urlopen(self.base + "/api/state") as response:
            state = json.load(response)
        self.assertEqual(state["track"]["title"], "把此刻写成一行光")

    def test_import_bad_lrc_and_unknown_endpoint(self):
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.post("/api/lyrics/import", {"lrc": "没有时间轴"})
        self.assertEqual(error.exception.code, 400)
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.post("/missing", {})
        self.assertEqual(error.exception.code, 404)

    def test_display_language_api(self):
        with urllib.request.urlopen(self.base + "/health") as response:
            self.assertIn("bilingual", json.load(response)["features"])
        self.bridge._apply({"syncedLyrics": "[00:00]外语原文", "translatedLyrics": "[00:00]中文翻译"})
        for mode in ("original", "chinese", "both"):
            with self.post("/api/display", {"mode": mode, "offset_ms": 100}) as response:
                self.assertEqual(response.status, 202)
            with urllib.request.urlopen(self.base + "/api/state") as response:
                state = json.load(response)
            self.assertEqual(state["lyrics"]["bilingual"], mode == "both")
            self.assertEqual(state["offset_ms"], 100)
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.post("/api/display", {"mode": "roma"})
        self.assertEqual(error.exception.code, 400)

    def test_search_and_explicit_selection(self):
        fixture = [{"id": 12, "trackName": "测试", "artistName": "作者", "duration": 10, "syncedLyrics": "[00:00]测试行"}]
        with patch("server.QQMusicCache.search", return_value=fixture):
            with self.post("/api/search", {"title": "测试"}) as response:
                self.assertEqual(response.status, 202)
            deadline = time.monotonic() + 2
            while self.bridge.search["status"] == "loading" and time.monotonic() < deadline:
                time.sleep(0.01)
            with self.post("/api/lyrics/select", {"id": 12}) as response:
                self.assertEqual(response.status, 202)
        self.assertEqual(self.bridge.snapshot()["lyrics"]["lines"][0]["text"], "测试行")


if __name__ == "__main__":
    unittest.main()
