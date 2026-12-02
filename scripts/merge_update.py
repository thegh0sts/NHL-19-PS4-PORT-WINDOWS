#!/usr/bin/env python3
"""Merge a PS4 update folder over its base game folder, as the console does.

PKG extractors usually leave the base game and its update side by side:
    <dir>/CUSA06534          (base 1.00)
    <dir>/CUSA06534-patch    (update 1.14; also -PATCH, -update, -UPDATE)
or under release names, paired by serial and version (the higher version is the update):
    <dir>/EP0006-CUSA11116_00-NHLICEHOCKEY2019-A0100-V0100_CZAR
    <dir>/EP0006-BACKPORT_5.05_CUSA11116_00-NHLICEHOCKEY2019-A0100-V0160_CZAR
This makes <dir>/CUSA06534-merged next to them: every base file hard-linked (no extra disk
space; the base folder is never written), then every update file linked over it. On a volume
without hard links the files are copied. A marker records the source folders and sizes, so later
launches reuse the merged folder. Prints the folder to play: the merged one, or the given
folder unchanged when it has no update beside it (already merged).
"""
import json
import os
import re
import shutil
import sys
from pathlib import Path

SUFFIXES = ('-patch', '-update', '_patch', '_update', ' patch', ' update')
MARKER = '.merged_update.json'
RELEASE = re.compile(r'(CUSA\d{5}).*-A(\d{4})-V(\d{4})', re.IGNORECASE)


def release_key(name: str):
    """(serial, app version, version) from a release name such as
    EP0006-CUSA11116_00-NHLICEHOCKEY2019-A0100-V0160_CZAR, else None."""
    m = RELEASE.search(name)
    if not m or name.lower().endswith('-merged'):
        return None
    return m.group(1).upper(), m.group(2), int(m.group(3))


def split(folder: Path):
    """(base, update) for a base or an update folder given by the user; update may be None."""
    name = folder.name
    for suffix in SUFFIXES:
        if name.lower().endswith(suffix):
            base = folder.with_name(name[:-len(suffix)])
            return (base, folder) if (base / 'eboot.bin').is_file() else (folder, None)
    if name.lower().endswith('-merged'):
        return folder, None
    for entry in folder.parent.iterdir() if folder.parent.is_dir() else ():
        if entry.is_dir() and entry != folder and entry.name.lower() in (name.lower() + s for s in SUFFIXES):
            if (entry / 'eboot.bin').is_file():
                return folder, entry
    key = release_key(name)
    if key and folder.parent.is_dir():
        same = []  # (version, folder) of the other releases of this game
        for entry in folder.parent.iterdir():
            other = release_key(entry.name)
            if entry != folder and other and other[:2] == key[:2] and (entry / 'eboot.bin').is_file():
                same.append((other[2], entry))
        later = [s for s in same if s[0] > key[2]]
        if later:  # the base game: its newest update
            return folder, max(later, key=lambda s: s[0])[1]
        earlier = [s for s in same if s[0] < key[2]]
        if earlier:  # the update: over the oldest release, the base game
            return min(earlier, key=lambda s: s[0])[1], folder
    return folder, None


def files(root: Path):
    for dirpath, _, names in os.walk(root):
        for n in names:
            p = Path(dirpath) / n
            yield p.relative_to(root), p


def signature(base: Path, update: Path):
    total = lambda root: sum(p.stat().st_size for _, p in files(root))
    return {'base': str(base.resolve()), 'update': str(update.resolve()),
            'base_bytes': total(base), 'update_bytes': total(update)}


def place(source: Path, target: Path, stats):
    """target becomes a link to (or a copy of) source; an existing target is replaced, never
    written through (it may be a link to a base file)."""
    target.parent.mkdir(parents=True, exist_ok=True)
    temp = target.with_name(target.name + '.merge-tmp')
    if temp.exists():
        temp.unlink()
    try:
        os.link(source, temp)
        stats['linked'] += 1
    except OSError:
        shutil.copy2(source, temp)
        stats['copied'] += 1
    os.replace(temp, target)


def merge(base: Path, update: Path) -> Path:
    merged = base.with_name(base.name + '-merged')
    sig = signature(base, update)
    marker = merged / MARKER
    try:
        if json.loads(marker.read_text(encoding='utf-8')) == sig:
            return merged
    except (OSError, ValueError):
        pass
    if merged.exists():
        shutil.rmtree(merged)
    stats = {'linked': 0, 'copied': 0}
    for rel, path in files(base):
        place(path, merged / rel, stats)
    for rel, path in files(update):
        place(path, merged / rel, stats)
    marker.write_text(json.dumps(sig, indent=1), encoding='utf-8')
    print(f'merge_update: {update.name} over {base.name} -> {merged} '
          f'({stats["linked"]} hard links, {stats["copied"]} copies)', file=sys.stderr)
    if stats['copied'] and not stats['linked']:
        print('merge_update: this drive has no hard links, so the game was copied '
              '(it uses as much space again)', file=sys.stderr)
    return merged


def main():
    # merge_update.py <game folder> [<update folder>]: the update folder (the launcher's "Update
    # folder") is for an update dumped somewhere else; empty or the game folder itself: found beside it.
    if len(sys.argv) not in (2, 3):
        raise SystemExit('usage: merge_update.py <game folder> [<update folder>]')
    folder = Path(sys.argv[1])
    if not (folder / 'eboot.bin').is_file():
        raise SystemExit(f'No eboot.bin in {folder}')
    chosen = sys.argv[2].strip() if len(sys.argv) == 3 else ''
    if chosen and Path(chosen).resolve() != folder.resolve():
        update = Path(chosen)
        if not (update / 'eboot.bin').is_file():
            raise SystemExit(f'No eboot.bin in the update folder {update}: choose the folder of the dumped update')
        print(merge(folder, update))
        return
    base, update = split(folder)
    print(merge(base, update) if update else folder)


if __name__ == '__main__':
    main()
