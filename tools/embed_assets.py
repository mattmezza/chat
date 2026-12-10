"""Package the installed PWA using Bare's template and asset types."""
import argparse
import gzip
import hashlib
import json
import mimetypes
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path)
parser.add_argument("--assets", type=Path, nargs="+", required=True)
parser.add_argument("--css", type=Path, required=True)
parser.add_argument("--templates", type=Path, nargs="+", required=True)
args = parser.parse_args()


def array(stream, symbol, data):
    print(f"static const unsigned char {symbol}[] = {{", file=stream)
    for start in range(0, len(data), 32):
        print(",".join(str(byte) for byte in data[start:start+32]) + ",", file=stream)
    print("};", file=stream)
    return f"{{(const char *){symbol}, sizeof({symbol})}}"


def asset(stream, symbol, path):
    special = {".webmanifest": "application/manifest+json", ".woff2": "font/woff2",
               ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8"}
    data = path.read_bytes()
    raw = array(stream, symbol, data)
    kind = special.get(path.suffix, mimetypes.guess_type(path)[0] or "application/octet-stream")
    fields = [f'.content_type="{kind}"', f".data={raw}"]
    packed = gzip.compress(data, compresslevel=9, mtime=0)
    if len(data) >= 1024 and len(packed) < len(data) * 0.9:
        fields.append(".gzip=" + array(stream, symbol + "_gzip", packed))
    etag = hashlib.sha256(data).hexdigest()[:16]
    fields.append(f'.etag="\\"{etag}\\""')
    return "{" + ",".join(fields) + "}"


with args.output.open("w") as stream:
    print('#include "chat_assets.h"\n#include "embedded.h"', file=stream)
    version = json.loads(Path("package.json").read_text())["devDependencies"]["svelte"]
    print("const char app_svelte_version[] = " + json.dumps(version) + ";", file=stream)
    templates = []
    for index, path in enumerate(args.templates):
        data = array(stream, f"template_{index}", path.read_bytes())
        templates.append(f'  {{.name="{path.stem}",.content={data}}},')
    print("static const bare_template templates[] = {", *templates, "};", sep="\n", file=stream)
    print("const bare_templates app_templates = {templates, sizeof(templates)/sizeof(*templates)};", file=stream)
    css = asset(stream, "css", args.css)
    print("const bare_str app_css = {(const char *)css, sizeof(css)};", file=stream)
    print(f"const bare_asset app_css_asset = {css};", file=stream)
    entries = []
    for i, path in enumerate(args.assets):
        entries.append(f'  {{"{path.name}",{asset(stream, f"asset_{i}", path)}}},')
    print("const ChatAsset chat_assets[] = {", *entries, "};", sep="\n", file=stream)
    print("const size_t chat_asset_count = sizeof(chat_assets)/sizeof(*chat_assets);", file=stream)
