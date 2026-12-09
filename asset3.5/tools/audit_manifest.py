#!/usr/bin/env python3
"""Audit the metadata in asset2.0/manifest.json using only the Python stdlib."""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "manifest",
        nargs="?",
        default="asset2.0/manifest.json",
        help="Path to the asset manifest (default: asset2.0/manifest.json)",
    )
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Exit non-zero if required provenance or license metadata is missing.",
    )
    args = parser.parse_args()

    path = Path(args.manifest)
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"ERROR: cannot read {path}: {exc}", file=sys.stderr)
        return 2

    files = data.get("files")
    if not isinstance(files, list):
        print("ERROR: manifest must contain a 'files' array.", file=sys.stderr)
        return 2

    seen = set()
    duplicate_paths = []
    missing_metadata = []
    missing_sha256 = []
    by_source = defaultdict(lambda: {"files": 0, "bytes": 0})
    by_license = Counter()
    by_extension = Counter()
    total_bytes = 0

    for index, entry in enumerate(files):
        if not isinstance(entry, dict):
            missing_metadata.append(f"entry[{index}] is not an object")
            continue
        asset_path = entry.get("path")
        if not isinstance(asset_path, str) or not asset_path:
            missing_metadata.append(f"entry[{index}] has no path")
            continue
        if asset_path in seen:
            duplicate_paths.append(asset_path)
        seen.add(asset_path)

        source = entry.get("source")
        license_name = entry.get("license")
        if not source or not license_name:
            missing_metadata.append(asset_path)
        size = entry.get("bytes", 0)
        if not isinstance(size, int) or size < 0:
            missing_metadata.append(f"{asset_path}: invalid byte count")
            size = 0
        total_bytes += size

        source_key = source or "MISSING"
        by_source[source_key]["files"] += 1
        by_source[source_key]["bytes"] += size
        by_license[license_name or "MISSING"] += 1
        by_extension[Path(asset_path).suffix.lower() or "[none]"] += 1
        if not entry.get("sha256"):
            missing_sha256.append(asset_path)

    print(f"Manifest: {path}")
    print(f"Entries: {len(files)} (declared: {data.get('count', 'not set')})")
    print(f"Declared bytes: {total_bytes} ({total_bytes / 1024**3:.3f} GiB)")
    print(f"Unique paths: {len(seen)}")
    print(f"Duplicate paths: {len(duplicate_paths)}")
    print(f"Missing source/license metadata: {len(missing_metadata)}")
    print(f"Missing SHA-256 fields: {len(missing_sha256)}")
    print("\nBy source:")
    for name, stats in sorted(by_source.items()):
        print(f"  {name}: {stats['files']} files, {stats['bytes']} bytes")
    print("\nBy declared license:")
    for name, count in sorted(by_license.items()):
        print(f"  {name}: {count}")
    print("\nBy extension:")
    for name, count in sorted(by_extension.items()):
        print(f"  {name}: {count}")

    if duplicate_paths:
        print("\nDuplicate paths:")
        for item in duplicate_paths:
            print(f"  {item}")
    if missing_metadata:
        print("\nMissing/invalid metadata:")
        for item in missing_metadata:
            print(f"  {item}")
    if missing_sha256:
        print("\nNOTE: SHA-256 is not recorded for every entry; this is an integrity-audit gap.")

    if duplicate_paths or (args.strict and missing_metadata):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
