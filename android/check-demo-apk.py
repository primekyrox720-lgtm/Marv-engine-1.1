from pathlib import Path
from zipfile import ZipFile
import os

LIMIT = 50_000_000

def below_limit(size):
    return size < LIMIT

# Concrete tests of the strict, decimal 50 MB rule.
assert below_limit(49_999_999)
assert not below_limit(50_000_000)
assert not below_limit(50_000_001)

expected = {'assets/' + l.strip() for l in Path('android/demo-assets.txt').read_text().splitlines() if l.strip() and not l.strip().startswith('#')}
apks = list(Path('android/app/build/outputs/apk/release').glob('*.apk'))
if len(apks) != 1:
    raise SystemExit(f'Un seul APK attendu : {len(apks)} trouves')
apk = apks[0]
size = apk.stat().st_size
with ZipFile(apk) as archive:
    bad = archive.testzip()
    if bad:
        raise SystemExit(f'APK corrompu : {bad}')
    actual = {n for n in archive.namelist() if n.startswith('assets/') and not n.endswith('/')}
    if actual != expected:
        raise SystemExit(f'Assets manquants : {sorted(expected-actual)} ; superflus : {sorted(actual-expected)}')
    libraries = [n for n in archive.namelist() if n.startswith('lib/') and n.endswith('.so')]
    if 'lib/arm64-v8a/libmarv.so' not in libraries:
        raise SystemExit('Moteur Marv natif absent')
    if any(not n.startswith('lib/arm64-v8a/') for n in libraries):
        raise SystemExit('Architecture supplementaire non autorisee')
summary = f'APK cotier : {size:,} octets ({size/1_000_000:.2f} Mo) ; {len(actual)} assets ; Marv natif ARM64.\n'
print(summary)
if os.environ.get('GITHUB_STEP_SUMMARY'):
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a') as output:
        output.write(summary)
if not below_limit(size):
    raise SystemExit('APK refuse : taille superieure ou egale a 50 000 000 octets')
