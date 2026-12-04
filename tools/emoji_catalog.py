"""Generate the picker catalog from Unicode's versioned emoji-test.txt.

Usage: python3 tools/emoji_catalog.py emoji-test.txt > assets/chat/emoji-catalog.json
"""
import json
from pathlib import Path
import re
import sys


tones = "🏻🏼🏽🏾🏿"
modifiers = str.maketrans("", "", tones + "\ufe0f")
groups = {}
entries = {}
variants = []
group = ""
for line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines():
    if line.startswith("# group: "):
        group = line.removeprefix("# group: ")
    elif match := re.fullmatch(r"([0-9A-F ]+)\s*; fully-qualified\s*# (\S+) E[\d.]+ (.+)", line):
        codes, glyph, name = match.groups()
        assert glyph == "".join(chr(int(code, 16)) for code in codes.split())
        key = glyph.translate(modifiers)
        used_tones = set(glyph) & set(tones)
        if used_tones:
            if len(used_tones) == 1:
                variants.append((key, tones.index(used_tones.pop()), glyph))
        else:
            entry = [glyph, name]
            entries[key] = entry
            groups.setdefault(group, []).append(entry)

for key, tone, glyph in variants:
    if entry := entries.get(key):
        if len(entry) == 2:
            entry.append([None] * len(tones))
        entry[2][tone] = glyph

print("{")
for i, (name, entries) in enumerate(groups.items(), 1):
    print(f"  {json.dumps(name)}: [")
    print(",\n".join("    " + json.dumps(entry, ensure_ascii=False) for entry in entries))
    print("  ]" + ("," if i < len(groups) else ""))
print("}")
