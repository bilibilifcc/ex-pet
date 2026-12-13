"""使用原创测试歌词验证 QQ 缓存索引与本地解析，不请求在线歌词。"""
import os
import pathlib
import tempfile
import unittest
from unittest.mock import patch

from qq_cache import QQMusicCache, discover_directories, similarity


class QQCacheTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.file = self.root / "测试歌手 - 测试歌曲 (原唱版) - 123 - 测试专辑_qm.qrc"
        self.file.write_text('[0,1000]原(0,500)创(500,500)\n[1000,1000]测试(1000,1000)', encoding="utf-8")
        self.provider = QQMusicCache([self.root])

    def tearDown(self):
        self.temp.cleanup()

    def test_indexes_original_only(self):
        for suffix in ("_qmts.qrc", "_qmRoma.qrc"):
            (self.root / ("测试歌手 - 测试歌曲 - 123 - 专辑" + suffix)).write_bytes(b"test")
        (self.root / "lyricinfo.dat").write_bytes(b"test")
        self.assertEqual(self.provider.status()["song_count"], 1)

    def test_local_decode_keeps_line_word_timestamps_and_no_http(self):
        with patch("urllib.request.urlopen", side_effect=AssertionError("不应访问网络")):
            results = self.provider.search("测试歌曲", "测试歌手")
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0]["qrc_lines"][0]["text"], "原创")
        self.assertEqual(results[0]["qrc_lines"][1]["time_ms"], 1000)
        self.assertEqual(results[0]["qrc_lines"][0]["words"][1]["start"], 500)
        self.assertEqual(results[0]["cache_path"], str(self.file))

    def test_decode_cache_is_invalidated_after_file_changes(self):
        first = self.provider.search("测试歌曲")
        self.assertTrue(first)
        self.file.write_text('[0,2000]修改后的原创测试', encoding="utf-8")
        self.provider.scan(force=True)
        second = self.provider.search("测试歌曲")
        self.assertEqual(second[0]["qrc_lines"][0]["text"], "修改后的原创测试")

    def test_translation_sidecar_and_independent_invalidation(self):
        translation = self.file.with_name(self.file.name[:-7] + "_qmts.qrc")
        roma = self.file.with_name(self.file.name[:-7] + "_qmRoma.qrc")
        translation.write_text("[00:00.00]中文测试\n[00:01.00]//", encoding="utf-8")
        roma.write_text("[00:00.00]不应读取音译", encoding="utf-8")
        first = self.provider.search("测试歌曲")
        self.assertEqual(first[0]["translation_lines"][0]["text"], "中文测试")
        self.assertNotIn("不应读取音译", str(first))
        translation.write_text("[00:00.00]翻译已更新", encoding="utf-8")
        self.provider.scan(force=True)
        second = self.provider.search("测试歌曲")
        self.assertEqual(second[0]["translation_lines"][0]["text"], "翻译已更新")
        translation.unlink()
        self.provider.scan(force=True)
        self.assertEqual(self.provider.search("测试歌曲")[0]["translation_lines"], [])

    def test_corrupt_translation_keeps_original(self):
        self.file.with_name(self.file.name[:-7] + "_qmts.qrc").write_bytes(b"bad")
        result = self.provider.search("测试歌曲")[0]
        self.assertEqual(result["qrc_lines"][0]["text"], "原创")
        self.assertEqual(result["translation_lines"], [])

    def test_does_not_fallback_to_unrelated_cache(self):
        self.assertEqual(self.provider.search("完全不相关的歌", "另一个人"), [])

    def test_corrupt_file_does_not_hide_valid_candidate(self):
        bad = self.root / "测试歌手 - 测试歌曲 (翻唱版) - 128 - 专辑_qm.qrc"
        bad.write_bytes(b"bad")
        results = self.provider.search("测试歌曲", "测试歌手")
        self.assertEqual(len(results), 1)
        self.assertTrue(self.provider.status()["last_error"])

    def test_discovers_user_configured_custom_cache_path(self):
        roaming = self.root / "Roaming/Tencent/QQMusic"
        roaming.mkdir(parents=True)
        cache = self.root / "有空格的缓存目录/QQMusicLyricNew"
        cache.mkdir(parents=True)
        (roaming / "WebkitCachePath.ini").write_text('[Cache]\nPath=' + str(cache.parent / 'WebkitCache'), encoding="utf-8")
        with patch.dict(os.environ, {"APPDATA": str(self.root / "Roaming"), "QQMUSIC_LYRIC_DIR": ""}):
            self.assertIn(cache.resolve(), discover_directories())

    def test_artist_alias_and_punctuation_only_search(self):
        self.assertEqual(similarity("RADWIMPS (ラッドウィンプス)", "RADWIMPS"), 1)
        self.assertEqual(similarity("!!!", "???"), 0)


if __name__ == "__main__":
    unittest.main()
