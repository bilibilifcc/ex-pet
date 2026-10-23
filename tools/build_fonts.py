"""Generate SD-card TTFs with Chinese, Japanese, Latin and Russian glyphs.

Build dependency: fonttools==4.67.0. The source is Noto Sans SC variable TTF
under SIL OFL 1.1; its SHA-256 must match the recorded original source.
"""
import argparse
import hashlib
import json
from pathlib import Path

import fontTools
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont


SOURCE_SHA256 = "763146584cf0710223441356b4395e279021b0806c196614377a7a0174ae074a"
RANGES = ((0x20, 0x7E), (0xA0, 0xFF), (0x400, 0x4FF),
          (0x2000, 0x206F), (0x3000, 0x30FF), (0x31F0, 0x31FF),
          (0x4E00, 0x9FFF), (0xFF00, 0xFFEF))
RUSSIAN = set(range(0x410, 0x450)) | {0x401, 0x451}


def build(source, output):
    if fontTools.__version__ != "4.67.0":
        raise ValueError("Install fonttools==4.67.0 for reproducible font generation")
    if hashlib.sha256(source.read_bytes()).hexdigest() != SOURCE_SHA256:
        raise ValueError("Source font SHA-256 does not match the recorded Noto Sans SC")
    codepoints = {cp for start, end in RANGES for cp in range(start, end + 1)}
    codepoints.add(0x2116)  # Russian numero sign.
    manifest = {"source": "Noto Sans SC", "source_sha256": SOURCE_SHA256,
                "generator": "fonttools==4.67.0", "format": "static TTF",
                "unicode_ranges": [f"U+{start:04X}-{end:04X}" for start, end in RANGES] + ["U+2116"],
                "russian_letters": 66, "fonts": []}
    output.mkdir(parents=True, exist_ok=True)
    for style, weight in (("Regular", 400), ("Medium", 500)):
        with TTFont(source, recalcTimestamp=False) as variable:
            font = instantiateVariableFont(variable, {"wght": weight}, inplace=False)
        options = subset.Options()
        options.recalc_timestamp = False
        worker = subset.Subsetter(options=options)
        worker.populate(unicodes=codepoints)
        worker.subset(font)
        if not RUSSIAN <= set(font.getBestCmap()):
            raise ValueError("Generated font is missing Russian letters")
        # Give derived fonts their own family and PostScript names.
        for record in list(font["name"].names):
            names = {1: "Lyrics Sans", 2: style, 3: f"Lyrics Sans {style}",
                     4: f"Lyrics Sans {style}", 6: f"LyricsSans-{style}",
                     16: "Lyrics Sans", 17: style}
            if record.nameID in names:
                font["name"].setName(names[record.nameID], record.nameID,
                                     record.platformID, record.platEncID, record.langID)
        filename = f"lyrics_{style.lower()}.ttf"
        path = output / filename
        font.save(path)
        font.close()
        data = path.read_bytes()
        manifest["fonts"].append({"file": filename, "weight": weight,
                                  "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    (output / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[1] / "sdcard/fonts")
    args = parser.parse_args()
    build(args.source, args.output)
