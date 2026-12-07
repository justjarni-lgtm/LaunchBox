#!/usr/bin/env python3
# ORION Media Center - Convert a local gameplay recording to an ORION preview.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    parser.add_argument("game_id")
    parser.add_argument("media", type=Path, help="local folder to receive the preview")
    args = parser.parse_args()
    if (not args.game_id or args.game_id in (".", "..")
            or any(char in args.game_id for char in ("/", chr(92), chr(13), chr(10), chr(0)))):
        parser.error("use a game title or ID without path separators")
    args.media.mkdir(parents=True, exist_ok=True)
    destination = args.media / (args.game_id + ".webp")
    if destination.exists():
        parser.error(f"{destination} already exists")
    with tempfile.TemporaryDirectory(dir=args.media) as staging:
        preview = Path(staging) / "preview.webp"
        subprocess.run(
            ["ffmpeg", "-v", "error", "-i", str(args.video.resolve()), "-t", "8",
             "-an", "-vf", "fps=12,scale=640:360:force_original_aspect_ratio=decrease",
             "-c:v", "libwebp_anim", "-quality", "70", "-loop", "0", str(preview)],
            check=True,
        )
        os.link(preview, destination)
    print(destination)


if __name__ == "__main__":
    main()
