"""Check shipped font assets, not just the generation code."""
import hashlib
import json
from pathlib import Path
import unittest

from fontTools.ttLib import TTFont


class FontAssetsTest(unittest.TestCase):
    def test_manifest_and_russian_coverage(self):
        directory = Path(__file__).resolve().parents[1] / "sdcard/fonts"
        manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
        russian = set(range(0x410, 0x450)) | {0x401, 0x451, 0x2116}
        multilingual = {ord(char) for char in "歌词音乐日本語ひらがなカタカナLatin123"}
        for entry in manifest["fonts"]:
            with self.subTest(font=entry["file"]):
                path = directory / entry["file"]
                data = path.read_bytes()
                self.assertEqual(len(data), entry["bytes"])
                self.assertEqual(hashlib.sha256(data).hexdigest(), entry["sha256"])
                with TTFont(path) as font:
                    self.assertNotIn("fvar", font)
                    self.assertEqual(font["OS/2"].usWeightClass, entry["weight"])
                    cmap = font.getBestCmap()
                    self.assertTrue((russian | multilingual) <= set(cmap))
                    for cp in russian:
                        glyph = font["glyf"][cmap[cp]]
                        self.assertTrue(glyph.isComposite() or glyph.numberOfContours > 0, hex(cp))


if __name__ == "__main__":
    unittest.main()
