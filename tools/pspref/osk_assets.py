# SPDX-License-Identifier: GPL-3.0-only
"""Fetches and prepares the on-screen keyboard's fonts and kana-kanji dictionary.

    python osk_assets.py <build cache>

The repository holds no binaries, so the build downloads pinned files once into its cache
and checks their digests. The fonts ship unmodified. The dictionary skk-ja.dic is made from
two dictionaries of https://github.com/skk-dev/dict (GPL-2.0-or-later): it keeps hiragana
readings and written forms inside JIS X 0208, without annotations or Lisp entries, as UTF-8
lines "reading/form/form" sorted by byte, general words before personal names. A letter at
the end of a reading marks a stem with an inflected ending. Licence texts and notices are in
runtime/assets/osk; docs/licenses/README.md lists versions and digests.
"""
from pathlib import Path
import hashlib
import re
import sys
import urllib.request

GOOGLE_FONTS = 'https://raw.githubusercontent.com/google/fonts/d50d12f162efc7bde4ce60f64b03949c56c9f317/ofl/'
SKK_REVISION = '0a164e6b990c5eb5b59eb7d8789f08865dc2f644'
SKK = f'https://raw.githubusercontent.com/skk-dev/dict/{SKK_REVISION}/'
FONTS = {
    'BIZUDPGothic-Bold.ttf': (GOOGLE_FONTS + 'bizudpgothic/', '30eba52fc837e8b62c97d4b82e6706583149fb7294e3712dd71a655eaea80a90'),
    'NanumGothic-Bold.ttf': (GOOGLE_FONTS + 'nanumgothic/', 'f96298f9fb18e364d2370f4c3ce948ac67a2b61af992d7234bc15c42b033c674'),
}
WORDS = {
    'SKK-JISYO.L': (SKK, 'c791f578d1b4040fce282db29bc22b2cc7ea46f83e269fab2e0fa779e2967e40'),
    'SKK-JISYO.jinmei': (SKK, '4da9ae6277170f9a3a493cfa1b529442a97585b648dddb0e6c4e4090f32c8224'),
}
DICTIONARY = 'skk-ja.dic'
DICTIONARY_SHA256 = 'd870bee4833e7ab263cd2b9448e62fb797fac09bc796230354ebb1941a7ebf56'
HEADER = f'''# Kana-kanji conversion dictionary of the PSPLLR on-screen keyboard.
# Made by osk_assets.py from SKK-JISYO.L and SKK-JISYO.jinmei,
# https://github.com/skk-dev/dict revision {SKK_REVISION}. Modified: annotations,
# Lisp entries, non-kana readings and forms outside JIS X 0208 are removed.
# Copyright (C) 1988-1995, 1997, 1999-2014 the SKK Development Team and the authors named
# in NOTICE-skk-ja.txt; copyright (C) 1993 Wnn Consortium. GPL-2.0-or-later, without warranty.
'''


def digest(data):
    return hashlib.sha256(data).hexdigest()


def fetch(directory, name, base, expected):
    path = directory / name
    if path.is_file() and digest(path.read_bytes()) == expected:
        return path
    print('Fetching keyboard asset:', base + name, flush=True)
    with urllib.request.urlopen(base + name, timeout=120) as response:
        data = response.read()
    if digest(data) != expected:
        raise ValueError('Keyboard asset digest mismatch: ' + name)
    directory.mkdir(parents=True, exist_ok=True)
    partial = path.with_name(name + '.part')
    partial.write_bytes(data)
    partial.replace(path)
    return path


def plain(form):
    """Only characters a two-byte JIS X 0208 code names."""
    try:
        return bool(form) and all(len(c.encode('euc_jp')) == 2 and c.encode('euc_jp')[0] >= 0xa1 for c in form)
    except UnicodeEncodeError:
        return False


def dictionary(sources):
    entries = {}
    for data in sources:
        for line in data.decode('euc_jp', 'replace').splitlines():
            match = re.fullmatch(r'([ぁ-ゖー]+[a-z]?) /(.*)/', line)
            if not match:
                continue
            forms = entries.setdefault(match[1], [])
            for form in match[2].split('/'):
                form = form.split(';')[0]
                if plain(form) and form not in forms:
                    forms.append(form)
    lines = sorted((reading + '/' + '/'.join(forms)).encode() for reading, forms in entries.items() if forms)
    return HEADER.encode() + b'\n'.join(lines) + b'\n'


def prepare(cache):
    """The shipped files by name, ready in the cache."""
    directory = Path(cache) / 'dependencies/osk'
    ready = {name: fetch(directory, name, *source) for name, source in FONTS.items()}
    words = directory / DICTIONARY
    if not words.is_file() or digest(words.read_bytes()) != DICTIONARY_SHA256:
        data = dictionary([fetch(directory, name, *source).read_bytes() for name, source in WORDS.items()])
        if digest(data) != DICTIONARY_SHA256:
            raise ValueError('Keyboard dictionary digest mismatch: ' + digest(data))
        words.write_bytes(data)
    ready[DICTIONARY] = words
    return ready


if __name__ == '__main__':
    for name, path in prepare(sys.argv[1]).items():
        print(digest(path.read_bytes()), path)
