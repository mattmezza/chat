"""Embed Super Simple Chat's public PWA assets in the bare executable."""
from pathlib import Path
import gzip
import hashlib
import mimetypes
import sys

special = {".webmanifest": "application/manifest+json", ".woff2": "font/woff2", ".js": "text/javascript; charset=utf-8"}
out = Path(sys.argv[1])
files = [Path(name) for name in sys.argv[2:]]


def array(stream, symbol, data):
    print(f"static const unsigned char {symbol}[] = {{", file=stream)
    for start in range(0, len(data), 32):
        print(",".join(str(byte) for byte in data[start:start+32]) + ",", file=stream)
    print("};", file=stream)


with out.open("w") as stream:
    print('#include "chat_assets.h"', file=stream)
    entries = []
    for i, file in enumerate(files):
        data = file.read_bytes()
        array(stream, f"asset_{i}", data)
        mime = special.get(file.suffix, mimetypes.guess_type(file)[0] or "application/octet-stream")
        packed = gzip.compress(data, compresslevel=9, mtime=0)
        # Fonts and images are already compressed; send a gzip variant only when it saves bytes.
        encoded = ""
        if len(data) >= 1024 and len(packed) < len(data) * 0.9:
            array(stream, f"asset_{i}_gzip", packed)
            encoded = f",.gzip={{(const char *)asset_{i}_gzip,sizeof(asset_{i}_gzip)}}"
        etag = hashlib.sha256(data).hexdigest()[:16]
        entries.append(f'  {{"{file.name}",{{.content_type="{mime}",.data={{(const char *)asset_{i},sizeof(asset_{i})}}'
                       f'{encoded},.etag="\\"{etag}\\""}}}},')
    print("const ChatAsset chat_assets[] = {", file=stream)
    print("\n".join(entries), file=stream)
    print("};\nconst size_t chat_asset_count = sizeof(chat_assets)/sizeof(*chat_assets);", file=stream)
