"""Stage data/ into data_build/ with the text assets gzipped.

ESPAsyncWebServer serves a `.gz` sibling automatically and sets Content-Encoding, so
compressing HTML, CSS, JS and SVG before upload costs nothing at runtime. On this
project it takes a cold load from about 141 KB to about 75 KB.

Sources stay editable in data/ - this only writes the staging directory that
platformio.ini points at, so `python -m http.server --directory data` still works for
local work.

Only the compressed copy is staged. Shipping both wastes flash, and some
ESPAsyncWebServer versions will serve whichever they find first, which silently undoes
the win and makes a stale asset very confusing to debug.

The main page is also inlined: its stylesheet and script are folded into index.html,
because each request to the board costs a flat 0.08 s whatever its size and a cold load
is mostly that overhead. Sources stay as three hand-editable files. The OTA page keeps
its own separate files - it has to work while the main page's assets are being replaced.

The firmware build runs this by itself (tools/stage_web.py, a pre-build step in
platformio.ini), and the OtaUpdates library then builds data_build/ into the firmware:
there is no separate filesystem image to upload any more. It can still be run by hand
to see the sizes.
"""

import gzip
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "data"
OUT = ROOT / "data_build"

# Already-compressed formats gain nothing and cost CPU to decode twice.
COMPRESS = {".html", ".css", ".js", ".svg", ".json", ".txt"}

# Pages whose local stylesheet and script are folded in, and so not staged on their own.
INLINE_PAGES = {"index.html"}
LINK_RE = re.compile(r'<link rel="stylesheet" href="(?P<file>[\w./-]+\.css)(?:\?v=[^"]*)?"\s*/?>')
# Local files only: a script from the board's root ("/ota/notice.js") is served by OtaUpdates.
SCRIPT_RE = re.compile(r'<script src="(?P<file>[\w.-][\w./-]*\.js)(?:\?v=[^"]*)?"></script>')

# Below this, the gzip header and the extra flash block cost more than they save.
MIN_BYTES = 512


SPIFFS_MAX_PATH = 31


# Pages that log the console version banner. They get the commit and branch on <body>.
STAMPED_PAGES = {"index.html"}


def build_stamp():
    """(commit, branch) of the code being staged, or None outside a git checkout.

    A release builds from a tag, which has no branch; the tag name stands in for it."""
    def git(*args):
        return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    try:
        commit = git("rev-parse", "--short", "HEAD")
        branch = git("branch", "--show-current") or os.environ.get("GITHUB_REF_NAME", "")
    except OSError:
        return None
    return (commit, branch) if commit and branch else None


def stamp_body(html, stamp):
    if not stamp:
        return html
    return re.sub(r"<body>", '<body data-version-commit="%s" data-version-branch="%s">' % stamp, html, count=1)


def inline_assets(html, inlined):
    def embed(tag):
        def sub(match):
            asset = SRC / match.group("file")
            inlined.add(asset)
            return "<%s>\n%s</%s>" % (tag, asset.read_text(encoding="utf-8"), tag)
        return sub

    html = LINK_RE.sub(embed("style"), html)
    return SCRIPT_RE.sub(embed("script"), html)


def main():
    if not SRC.is_dir():
        raise SystemExit("no data/ directory at %s" % SRC)

    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True)

    raw_total = 0
    out_total = 0
    rows = []

    files = [p for p in sorted(SRC.rglob("*")) if not p.is_dir()]
    inlined = set()
    pages = {}
    stamp = build_stamp()
    for path in files:
        if path.name in INLINE_PAGES or path.name in STAMPED_PAGES:
            html = path.read_text(encoding="utf-8")
            if path.name in INLINE_PAGES:
                html = inline_assets(html, inlined)
            pages[path] = stamp_body(html, stamp).encode("utf-8")

    for path in files:
        if path in inlined:
            continue
        rel = path.relative_to(SRC)
        dest = OUT / rel
        dest.parent.mkdir(parents=True, exist_ok=True)

        raw = pages.get(path) or path.read_bytes()
        raw_total += len(raw)

        if path.suffix.lower() in COMPRESS and len(raw) >= MIN_BYTES:
            packed = gzip.compress(raw, 9)
            # Compression that does not pay for itself is just a decode cost.
            if len(packed) < len(raw):
                dest.with_suffix(dest.suffix + ".gz").write_bytes(packed)
                out_total += len(packed)
                rows.append((str(rel), len(raw), len(packed)))
                continue

        dest.write_bytes(raw)
        out_total += len(raw)
        rows.append((str(rel), len(raw), len(raw)))

    # SPIFFS stores the whole path in 32 bytes including the terminator. mkspiffs only
    # logs a longer one and carries on, so the file is silently missing on the board.
    too_long = sorted("/" + p.relative_to(OUT).as_posix() for p in OUT.rglob("*")
                      if p.is_file() and len("/" + p.relative_to(OUT).as_posix()) > SPIFFS_MAX_PATH)
    if too_long:
        raise SystemExit("path longer than %d characters, SPIFFS would drop it:\n  %s"
                         % (SPIFFS_MAX_PATH, "\n  ".join(too_long)))

    width = max(len(r[0]) for r in rows)
    print("%-*s %10s %10s" % (width, "asset", "raw", "staged"))
    print("-" * (width + 22))
    for name, raw, packed in rows:
        mark = "" if raw == packed else "  gz"
        print("%-*s %9.1fK %9.1fK%s" % (width, name, raw / 1024.0, packed / 1024.0, mark))
    print("-" * (width + 22))
    print("%-*s %9.1fK %9.1fK   (%.0f%% smaller)"
          % (width, "TOTAL", raw_total / 1024.0, out_total / 1024.0,
             100.0 * (raw_total - out_total) / raw_total))
    print("\nStamped %s" % ("commit %s on %s" % stamp if stamp else "nothing - not a git checkout"))
    print("Staged into %s, which the firmware build embeds." % OUT.name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
