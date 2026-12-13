import copy
import unittest
from languages import attach_translations, project_lyrics
from server import Bridge


class LanguageTests(unittest.TestCase):
    def original(self):
        return [{"time_ms": 1007, "text": "外语第一句", "words": [{"text": "外语第一句", "start": 1007, "end": 1900}]},
                {"time_ms": 2008, "text": "外语第二句", "words": []},
                {"time_ms": 3000, "text": "外语第三句", "words": []}]

    def paired(self):
        return attach_translations(self.original(), [{"time_ms": 1000, "text": "中文第一句"},
            {"time_ms": 2000, "text": "//"}, {"time_ms": 3000, "text": "中文第三句"}])

    def test_timestamp_alignment_missing_rows_and_placeholders(self):
        lines = self.paired()
        self.assertEqual(lines[0]["translation"], "中文第一句")
        self.assertNotIn("translation", lines[1])
        self.assertEqual(lines[2]["translation"], "中文第三句")
        unrelated = attach_translations(self.original(), [{"time_ms": 1500, "text": "时间不符"}])
        self.assertTrue(all("translation" not in row for row in unrelated))
        self.assertNotIn("translation", self.original()[0])

    def test_three_modes_and_no_fabricated_word_timings(self):
        lyrics = {"lines": self.paired(), "plain": ""}
        original = copy.deepcopy(lyrics)
        foreign = project_lyrics(lyrics, "original")
        chinese = project_lyrics(lyrics, "chinese")
        both = project_lyrics(lyrics, "both")
        self.assertFalse(foreign["bilingual"])
        self.assertEqual(chinese["lines"][0]["text"], "中文第一句")
        self.assertEqual(chinese["lines"][0]["words"], [])
        self.assertEqual(chinese["lines"][1]["text"], "外语第二句")
        self.assertTrue(both["bilingual"])
        self.assertEqual(both["lines"][0]["words"], foreign["lines"][0]["words"])
        self.assertEqual(lyrics, original)
        for mode in ("chinese", "both"):
            fallback = project_lyrics({"lines": self.original()}, mode)
            self.assertFalse(fallback["translation_available"])
            self.assertEqual(fallback["lines"][0]["text"], "外语第一句")
        with self.assertRaises(ValueError):
            project_lyrics(lyrics, "roma")

    def test_api_mode_switch_keeps_position_and_source(self):
        bridge = Bridge()
        bridge.track = {"title": "原创测试", "status": "paused", "position_ms": 1500}
        bridge._apply({"qrc_lines": self.original(), "translatedLyrics": "[00:01.00]中文第一句"})
        for mode in ("original", "chinese", "both", "original"):
            bridge.command("/api/display", {"mode": mode})
            snapshot = bridge.snapshot()
            self.assertEqual(snapshot["lyrics"]["display_mode"], mode)
            self.assertEqual(snapshot["track"]["position_ms"], 1500)
        self.assertEqual(bridge.lyrics["lines"][0]["text"], "外语第一句")
        with self.assertRaises(ValueError):
            bridge.command("/api/display", {"mode": "invalid"})


if __name__ == "__main__":
    unittest.main()
