#!/usr/bin/env python3
"""Package independent updates from a verified Limitless PS5 staging folder."""

import argparse
import hashlib
import json
import re
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

TITLE_ID = "PPSA99062"
RUNTIME_TABLE = Path(__file__).resolve().parents[1] / "src/orion/runtime_updates.inc"
RUNTIMES = tuple(re.findall(
    r"^LIMITLESS_RUNTIME\([a-z0-9]+, ([a-z0-9]+)\)$",
    RUNTIME_TABLE.read_text(encoding="ascii"), re.MULTILINE,
))
MAX_ARCHIVE = 160 << 20


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", required=True, type=Path, help="existing Limitless title folder")
    parser.add_argument("--output", required=True, type=Path, help="new output directory")
    parser.add_argument("--inspect-tool", required=True, type=Path, help="existing ps5-native-tool")
    parser.add_argument("--base-checksums", type=Path, help="existing release SHA256SUMS to extend")
    parser.add_argument("runtime", nargs="+", choices=RUNTIMES)
    args = parser.parse_args()
    metadata = args.stage / "sce_sys/param.json"
    identity = json.loads(metadata.read_text(encoding="utf-8"))
    if identity.get("titleId") != TITLE_ID:
        parser.error(f"the staged title ID must be {TITLE_ID}")
    version = identity.get("contentVersion")
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]{2}\.[0-9]{3}\.[0-9]{3}", version):
        parser.error("the staged title needs a valid contentVersion")
    if args.output.exists():
        parser.error("the output directory already exists")

    names = dict.fromkeys(args.runtime)
    base_sums = {}
    if args.base_checksums:
        for line in args.base_checksums.read_text(encoding="ascii").splitlines():
            if not line:
                continue
            match = re.fullmatch(r"([0-9a-fA-F]{64}) [ *]([A-Za-z0-9_.-]+)", line)
            if match is None or match[2] in base_sums:
                parser.error("invalid or duplicate entry in existing SHA256SUMS")
            base_sums[match[2]] = match[1].lower()
    for name in names:
        if f"limitless-{name}-runtime.zip" in base_sums:
            parser.error(f"existing SHA256SUMS already lists the {name} runtime")
        binary = args.stage / f"{name}.bin"
        if not binary.is_file() or binary.is_symlink() or binary.stat().st_size == 0:
            parser.error(f"missing staged runtime: {binary}")
        inspected = subprocess.run(
            [str(args.inspect_tool.resolve()), "self", "--inspect", "--file", str(binary)],
            capture_output=True, text=True, check=False,
        )
        if inspected.returncode or "integrity: valid" not in inspected.stdout.splitlines():
            parser.error(f"runtime failed SELF integrity inspection: {binary}")

    # Stage the entire set beside the destination. Publish nothing here.
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temporary:
        pending = Path(temporary) / "release"
        pending.mkdir()
        sums = [f"{checksum}  {name}\n" for name, checksum in base_sums.items()]
        for name in names:
            archive = pending / f"limitless-{name}-runtime.zip"
            with ZipFile(archive, "w", ZIP_DEFLATED) as package:
                package.write(metadata, f"{TITLE_ID}/sce_sys/param.json")
                package.write(args.stage / f"{name}.bin", f"{TITLE_ID}/{name}.bin")
            if archive.stat().st_size > MAX_ARCHIVE:
                parser.error(f"{archive.name} exceeds the runtime downloader's limit")
            with ZipFile(archive) as package:
                if package.testzip() is not None:
                    parser.error(f"corrupt runtime archive: {archive.name}")
            sums.append(f"{digest(archive)}  {archive.name}\n")
        (pending / "SHA256SUMS").write_text("".join(sums), encoding="ascii")
        pending.rename(args.output)
    print(f"Prepared {len(names)} runtime update archives in {args.output}")


if __name__ == "__main__":
    main()
