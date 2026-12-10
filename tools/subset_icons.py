#!/usr/bin/env python3
"""Regenerate the Lucide subset after changing pwa/styles/icons.css.

Run npm ci and install fonttools[woff], then run python3 tools/subset_icons.py.
"""

import re
from pathlib import Path

from fontTools import subset

root = Path(__file__).resolve().parent.parent
css = (root / "pwa/styles/icons.css").read_text()
codepoints = sorted({int(value, 16) for value in re.findall(r'content:"\\([0-9a-f]+)"', css)})
if not codepoints:
    raise SystemExit("No icon codepoints found in pwa/styles/icons.css")

subset.main([
    str(root / "node_modules/lucide-static/font/lucide.woff2"),
    "--unicodes=" + ",".join(f"{codepoint:X}" for codepoint in codepoints),
    "--no-ignore-missing-unicodes",
    # The CSS selects glyphs by codepoint.
    "--drop-tables+=GSUB",
    "--flavor=woff2",
    "--output-file=" + str(root / "pwa/public/icons.woff2"),
])
