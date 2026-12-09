#!/usr/bin/env python3
"""Verify the Android demo asset allowlist and, optionally, the APK contents."""
from pathlib import Path
import argparse
import re
import shlex
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "android" / "demo-assets.txt"
GAME_CPP = ROOT / "game" / "Game.cpp"
WORLD_LAYOUT = ROOT / "assets" / "world" / "port.txt"

def fail(message: str) -> None:
    print(f"ERROR: {message}", file=sys.stderr)
    raise SystemExit(1)

def array_strings(source: str, name: str) -> list[str]:
    match = re.search(
        rf'const char\s*\*\s*{re.escape(name)}\s*\[\]\s*=\s*\{{(.*?)\}}\s*;',
        source,
        re.S,
    )
    if not match:
        fail(f"tableau C++ introuvable : {name}")
    return re.findall(r'"([^"]+)"', match.group(1))

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--apk", type=Path, help="APK a controler apres compilation")
args = parser.parse_args()

if not MANIFEST.is_file() or not GAME_CPP.is_file() or not WORLD_LAYOUT.is_file():
    fail("manifeste, Game.cpp ou assets/world/port.txt introuvable")

manifest_lines = [
    line.strip() for line in MANIFEST.read_text(encoding="utf-8").splitlines()
    if line.strip() and not line.lstrip().startswith("#")
]
if len(manifest_lines) != len(set(manifest_lines)):
    fail("chemins dupliques dans android/demo-assets.txt")
if any(path.startswith("/") or ".." in Path(path).parts or "\\" in path for path in manifest_lines):
    fail("chemin absolu ou traversal interdit dans android/demo-assets.txt")

game = GAME_CPP.read_text(encoding="utf-8")
layout = WORLD_LAYOUT.read_text(encoding="utf-8")
used: set[str] = {"world/port.txt"}
used.update(re.findall(r'"((?:materials|models)/[^"]+)"', game))

clips = array_strings(game, "kClipFiles")
avatars = array_strings(game, "avatarFiles")
used.update(f"characters/rocketbox/animations/{name}.glb" for name in clips)
used.update(f"characters/rocketbox/avatars/{name}.glb" for name in avatars)

for line_number, raw_line in enumerate(layout.splitlines(), 1):
    line = raw_line.split("#", 1)[0].strip()
    if not line:
        continue
    try:
        tokens = shlex.split(line)
    except ValueError as exc:
        fail(f"syntaxe invalide dans port.txt ligne {line_number}: {exc}")
    if tokens and tokens[0] == "asset":
        if len(tokens) < 5:
            fail(f"definition asset incomplete dans port.txt ligne {line_number}")
        used.update(tokens[4:])

manifest = set(manifest_lines)
missing_from_manifest = sorted(used - manifest)
unused_in_manifest = sorted(manifest - used)

def source_file(path: str) -> Path:
    if path.startswith(("asset2.0/", "asset3.5/")):
        return ROOT / path
    return ROOT / "assets" / path

missing_files = sorted(path for path in manifest if not source_file(path).is_file())
if missing_from_manifest or unused_in_manifest or missing_files:
    if missing_from_manifest:
        print("Fichiers runtime absents du manifeste:")
        print("\n".join(f"  + {p}" for p in missing_from_manifest))
    if unused_in_manifest:
        print("Fichiers du manifeste non references par le jeu:")
        print("\n".join(f"  - {p}" for p in unused_in_manifest))
    if missing_files:
        print("Fichiers declares mais absents du depot:")
        print("\n".join(f"  ! {p}" for p in missing_files))
    raise SystemExit(1)

total_bytes = sum(source_file(path).stat().st_size for path in manifest)
print(f"OK: {len(manifest)} fichiers runtime, tous references et presents.")
print(f"Taille brute des assets embarques: {total_bytes / (1024 * 1024):.2f} MiB.")

if args.apk:
    if not args.apk.is_file():
        fail(f"APK introuvable: {args.apk}")
    try:
        with zipfile.ZipFile(args.apk) as apk:
            packaged = {
                name[len("assets/"):]
                for name in apk.namelist()
                if name.startswith("assets/") and not name.endswith("/")
            }
    except (OSError, zipfile.BadZipFile) as exc:
        fail(f"APK illisible: {exc}")
    extra = sorted(packaged - manifest)
    absent = sorted(manifest - packaged)
    if extra or absent:
        if extra:
            print("Ressources embarquees non autorisees:")
            print("\n".join(f"  + {p}" for p in extra))
        if absent:
            print("Ressources attendues absentes de l'APK:")
            print("\n".join(f"  - {p}" for p in absent))
        raise SystemExit(1)
    print(f"OK APK: exactement {len(packaged)} fichiers assets, aucun fichier supplementaire.")
