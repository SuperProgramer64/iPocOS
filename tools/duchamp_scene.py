#!/usr/bin/env python3
"""Conservative host-only scene guard; unknown screens must not become benchmarks.

Compile the companion Swift OCR reader once, then pass --ocr PATH. No phone
commands, animations, permanent profiler or network service are started here.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import unicodedata


def normalized(value):
    value = ''.join(c for c in unicodedata.normalize('NFKD', value)
                    if not unicodedata.combining(c)).lower()
    return re.sub(r'[^a-z0-9]', '', value)


def classify(lines):
    labels = {normalized(line) for line in lines}
    if any('bibliotecadeapps' in s or 'applibrary' in s for s in labels):
        return 'app-library'
    if any('sugerenciasdesiri' in s or 'sirisuggestions' in s for s in labels):
        return 'spotlight'
    # Require several independent labels. A switcher card/app title is insufficient.
    second = {'books', 'stocks', 'watch', 'freeform', 'shortcuts', 'findmy',
              'itunesstore', 'continuity', 'xcodepreviews'}
    first = {'facetime', 'photos', 'mail', 'notes', 'reminders', 'clock',
             'settings', 'maps', 'health', 'podcasts'}
    if len(labels & second) >= 5:
        return 'home-second'
    if len(labels & first) >= 5:
        return 'home-first'
    return 'unknown'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--ocr', type=Path, required=True)
    parser.add_argument('--expect', choices=('app-library', 'spotlight', 'home-first', 'home-second'))
    args = parser.parse_args()
    result = subprocess.run([str(args.ocr.resolve()), str(args.image.resolve())],
                            capture_output=True, text=True, timeout=20)
    if result.returncode:
        raise RuntimeError(result.stderr)
    document = json.loads(result.stdout)
    document['scene'] = classify(document['lines'])
    document['expected'] = args.expect
    document['matches'] = args.expect is None or document['scene'] == args.expect
    print(json.dumps(document, ensure_ascii=False))
    return 0 if document['matches'] else 3


if __name__ == '__main__':
    raise SystemExit(main())
