#!/usr/bin/env python3
"""Write dist/manifest.json for firmware updates (see lib/traincore/ota.h).

  tools/make_manifest.py v1.3.0 https://github.com/OWNER/REPO/releases/download/v1.3.0 dist/traintracker-*-app.bin

Devices fetch .../releases/latest/download/manifest.json, and install an
image only if its size and SHA-256 match what is listed here.
"""
import hashlib
import json
import os
import re
import sys


def main():
    version, base, images = sys.argv[1], sys.argv[2].rstrip("/"), sys.argv[3:]
    boards = {}
    for path in images:
        m = re.fullmatch(r"traintracker-(\w+)-app\.bin", os.path.basename(path))
        if not m:
            sys.exit(f"unexpected image name: {path}")
        data = open(path, "rb").read()
        if data[:1] != b"\xe9":
            sys.exit(f"{path} is not an ESP32 app image")
        boards[m.group(1)] = {
            "url": f"{base}/{os.path.basename(path)}",
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        }
    if not boards:
        sys.exit("no images")
    out = os.path.join(os.path.dirname(images[0]), "manifest.json")
    with open(out, "w") as f:
        json.dump({"version": version, "boards": boards}, f, indent=1)
    print(f"{out}: {version}, {', '.join(sorted(boards))}")


if __name__ == "__main__":
    main()
