"""Embed Super Simple Chat's public PWA assets in the bare executable."""
from pathlib import Path
import mimetypes
import sys

special = {".webmanifest": "application/manifest+json", ".woff2": "font/woff2", ".js": "text/javascript; charset=utf-8"}
out = Path(sys.argv[1])
files = [Path(name) for name in sys.argv[2:]]
with out.open("w") as stream:
    print('#include "chat_assets.h"', file=stream)
    for i, file in enumerate(files):
        data = file.read_bytes()
        print(f"static const unsigned char asset_{i}[] = {{", file=stream)
        for start in range(0, len(data), 32):
            print(",".join(str(byte) for byte in data[start:start+32]) + ",", file=stream)
        print("};", file=stream)
    print("const ChatAsset chat_assets[] = {", file=stream)
    for i, file in enumerate(files):
        mime = special.get(file.suffix, mimetypes.guess_type(file)[0] or "application/octet-stream")
        print(f'  {{"{file.name}","{mime}",{{(const char *)asset_{i},sizeof(asset_{i})}}}},', file=stream)
    print("};\nconst size_t chat_asset_count = sizeof(chat_assets)/sizeof(*chat_assets);", file=stream)
