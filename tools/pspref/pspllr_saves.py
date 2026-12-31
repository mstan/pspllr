# SPDX-License-Identifier: MIT
"""A title's saves, as the launcher's Save row shows, imports and clears them.

A PSP save is a folder: PARAM.SFO and the files it names. They all live in one place, SAVEDATA below the
profile's memory stick. An import only reads its source. Whatever it replaces, and whatever Clear takes
away, goes to SAVEDATA-backup/<date> beside it."""
from datetime import datetime
from pathlib import Path
import os
import re
import shutil
import struct
import tempfile

LIMIT = 64 * 1024 * 1024
NO_SAVE = 'There is no PSP save in this folder. Choose the folder that holds PARAM.SFO, or a folder with several of them.'


def record(folder):
    """The fields of PARAM.SFO that are text, or ValueError."""
    data = (Path(folder) / 'PARAM.SFO').read_bytes()
    try:
        magic, _, keys, values, count = struct.unpack_from('<4sIIII', data)
        if magic != b'\0PSF' or count > 256: raise ValueError
        found = {}
        for at in range(count):
            key, form, size, _, value = struct.unpack_from('<HHIII', data, 20 + 16 * at)
            if form == 0x0204:
                found[data[keys + key:].split(b'\0')[0].decode('ascii')] = data[values + value:values + value + size].split(b'\0')[0].decode('utf-8', 'replace')
        return found
    except (struct.error, ValueError) as error:
        raise ValueError('damaged PARAM.SFO') from error


def linked(path):
    status = path.lstat()
    return path.is_symlink() or bool(getattr(status, 'st_file_attributes', 0) & 0x400)


def candidates(source):
    """The save folders in what the player chose: one save, a folder of saves, or a copied memory stick."""
    for root in (source, source / 'SAVEDATA', source / 'PSP/SAVEDATA'):
        if (root / 'PARAM.SFO').is_file(): return [root]
        found = sorted(entry for entry in root.iterdir() if entry.is_dir() and (entry / 'PARAM.SFO').is_file()) if root.is_dir() else []
        if found: return found
    return []


def check(folder, ids):
    """The name a save must have for the game to find it, or ValueError with the reason to leave it out."""
    if linked(folder): raise ValueError('a link')
    entries = list(folder.iterdir())
    if any(linked(entry) or not entry.is_file() for entry in entries): raise ValueError('not only files')
    fields = record(folder)
    name = fields.get('SAVEDATA_DIRECTORY') or folder.name
    if not re.fullmatch(r'[A-Za-z0-9_-]{9,64}', name): raise ValueError('no game id')
    if fields.get('CATEGORY') != 'MS': raise ValueError('not a save')
    if not name.startswith(tuple(ids)): raise ValueError('another game')
    if len(entries) > 64 or sum(entry.stat().st_size for entry in entries) > LIMIT: raise ValueError('too large')
    if len(entries) < 2: raise ValueError('no data')
    return name


def same(left, right):
    files = lambda folder: {entry.name: entry.stat().st_size for entry in folder.iterdir() if entry.is_file()}
    names = files(left)
    return names == files(right) and all((left / name).read_bytes() == (right / name).read_bytes() for name in names)


class Saves:
    def __init__(self, memstick, ids):
        self.root, self.ids = Path(memstick) / 'PSP/SAVEDATA', tuple(ids)

    def own(self):
        if not self.root.is_dir(): return []
        return sorted(entry for entry in self.root.iterdir() if entry.name.startswith(self.ids) and (entry / 'PARAM.SFO').is_file())

    def shown(self):
        count = len(self.own())
        return '' if not count else '1 save' if count == 1 else f'{count} saves'

    def _put_away(self, folders):
        """Move saves to a dated folder; undone if one of them cannot be moved."""
        base = self.root.parent / 'SAVEDATA-backup'; base.mkdir(parents=True, exist_ok=True)
        stamp = datetime.now().strftime('%Y%m%d-%H%M%S'); target = base / stamp; number = 1
        while target.exists(): number += 1; target = base / f'{stamp}-{number}'
        target.mkdir(); moved = []
        try:
            for folder in folders: os.rename(folder, target / folder.name); moved.append(folder)
        except OSError:
            for folder in moved: os.rename(target / folder.name, folder)
            target.rmdir()
            raise
        return target

    def take(self, source, only_new=False):
        """Copy every save of this title in, and say what was taken and what was not. Nothing taken is a ValueError."""
        source = Path(source)
        if not source.is_dir(): raise ValueError(NO_SAVE)
        source = source.resolve(); self.root.mkdir(parents=True, exist_ok=True)
        if self.root.resolve() in (source, *source.parents): raise ValueError('That folder already holds the current saves.')
        found, taken, skipped, same_already, replaced = candidates(source), {}, [], [], None
        if not found: raise ValueError(NO_SAVE)
        with tempfile.TemporaryDirectory(prefix='.import-', dir=self.root.parent) as staging:
            for folder in found:
                try:
                    name = check(folder, self.ids)
                    if name in taken: raise ValueError('twice')
                    if (self.root / name).is_dir() and (only_new or same(folder, self.root / name)): same_already.append(name); continue
                    shutil.copytree(folder, Path(staging) / name)
                except (OSError, ValueError) as error:
                    skipped.append(f'{folder.name} ({error if type(error) is ValueError else "cannot be read"})'); continue
                taken[name] = Path(staging) / name
            old = [self.root / name for name in taken if (self.root / name).exists()]
            if old: replaced = self._put_away(old)
            done = []
            try:
                for name, folder in taken.items(): os.rename(folder, self.root / name); done.append(name)
            except OSError:
                for name in done: shutil.rmtree(self.root / name)
                for folder in old: os.rename(replaced / folder.name, folder)
                raise
        words = lambda names: ', '.join(names[:6]) + (f' and {len(names) - 6} more' if len(names) > 6 else '')
        parts = []
        if taken: parts.append(f'Imported {words(list(taken))}.')
        if replaced: parts.append(f'What was there before is in {replaced.parent.name}/{replaced.name}.')
        if same_already: parts.append(f'Already here: {words(same_already)}.')
        if skipped: parts.append(f'Left out: {words(skipped)}.')
        if not taken and not same_already: raise ValueError(f'No save of this game ({", ".join(self.ids)}) in this folder. ' + parts[-1])
        return ' '.join(parts)

    def clear(self):
        folders = self.own()
        if not folders: return 'There is no save to clear.'
        target = self._put_away(folders)
        return f'Your saves are now in {target.parent.name}/{target.name}.'
