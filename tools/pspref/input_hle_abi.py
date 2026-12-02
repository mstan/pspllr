# SPDX-License-Identifier: GPL-3.0-only
"""Read the pinned host's public HLE registration ABI for offline import linking.

The order and encoding come from upstream HLETables.cpp/RegisterAllModules
and HLE.cpp/GetSyscallOp. This reads source declarations; it edits no source.
"""
from pathlib import Path
import re

_LITERAL = r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
_TOKEN = re.compile(_LITERAL + r'|//[^\n]*|/\*.*?\*/', re.S)


def without_comments(text):
    return _TOKEN.sub(lambda m: ' ' * len(m[0]) if m[0].startswith(('/',)) else m[0], text)


def block(text, start):
    # Ignore braces inside C++ strings/characters while finding the declaration.
    masked = re.sub(_LITERAL, lambda m: ' ' * len(m[0]), text)
    depth = 0
    for end in range(start, len(masked)):
        if masked[end] == '{': depth += 1
        elif masked[end] == '}':
            depth -= 1
            if depth == 0: return text[start + 1:end]
    raise ValueError('Incomplete upstream HLE declaration')


def read_abi(upstream):
    root = Path(upstream) / 'Core/HLE'
    arrays, functions = {}, {}
    for path in root.glob('*.cpp'):
        text = without_comments(path.read_text(encoding='utf-8'))
        for match in re.finditer(r'\bHLEFunction\s+(\w+)\s*\[\s*\]\s*=\s*\{', text):
            body = block(text, match.end() - 1)
            arrays[match[1]] = [int(x, 0) for x in re.findall(r'\{\s*(0[xX][0-9A-Fa-f]+|0)\s*,', body)]
        for match in re.finditer(r'\bvoid\s+(Register\w+)\s*\(\s*\)\s*\{', text):
            functions[match[1]] = block(text, match.end() - 1)
    tables = without_comments((root / 'HLETables.cpp').read_text(encoding='utf-8'))
    match = re.search(r'\bmoduleList\[\]\s*=\s*\{', tables)
    if not match: raise ValueError('Upstream HLE module list is absent')
    builtins = []
    for row in re.finditer(r'\{\s*"([^"]+)"([^{}]*)\}', block(tables, match.end() - 1)):
        table = re.search(r',\s*(\w+)\s*$', row[2])
        builtins.append((row[1], arrays[table[1]] if table else []))
    modules = []

    def register(name, ancestors=()):
        if name in ancestors or name not in functions:
            raise ValueError('Unsupported upstream HLE registration: ' + name)
        body = functions[name]; events = []
        for item in re.finditer(r'\b(Register_\w+)\(\s*\)\s*;', body):
            events.append((item.start(), 'call', item[1]))
        for item in re.finditer(r'RegisterHLEModule\(\s*"([^"]+)"\s*,([^;]+)\)\s*;', body):
            table = re.search(r',\s*(\w+)\s*$', item[2])
            if not table: raise ValueError('Unsupported HLE table registration')
            nids = [] if table[1] in ('nullptr', 'NULL') else arrays[table[1]]
            events.append((item.start(), 'module', (item[1], nids)))
        if name == 'RegisterAllModules':
            at = body.find('for (int i = 0; i < numModules; i++)')
            if at < 0: raise ValueError('Unsupported upstream builtin registration order')
            events.append((at, 'builtins', None))
        for _, kind, value in sorted(events):
            if kind == 'call': register(value, (*ancestors, name))
            elif kind == 'module': modules.append(value)
            else: modules.extend(builtins)

    register('RegisterAllModules')
    abi = {}
    for module_index, (name, nids) in enumerate(modules):
        if name not in abi:
            abi[name] = {nid: 12 | (module_index << 18) | (index << 6) for index, nid in enumerate(nids)}
            abi[name][None] = 0x0003ffcc | (module_index << 18)
    for match in re.finditer(r'\{\s*"([^"]+)"\s*,\s*\{([^}]+)\}\s*\}', tables):
        nids = [int(x, 0) for x in re.findall(r'0[xX][0-9A-Fa-f]+|\b0\b', match[2])]
        module = abi.get(match[1], {})
        if nids and nids[0] in module:
            for alias in nids[1:]:
                if alias: module.setdefault(alias, module[nids[0]])
    return abi


def native_imports(upstream):
    """The pinned runtime's default real-library selections, by import name."""
    text=without_comments((Path(upstream)/'Core/HLE/HLE.cpp').read_text(encoding='utf-8'))
    match=re.search(r'DisableHLEFlags AlwaysDisableHLEFlags\(\)\s*\{',text)
    flags=set(re.findall(r'DisableHLEFlags::(\w+)',block(text,match.end()-1)))
    return {name for name,flag in re.findall(
        r'\{\s*"[^"]+"\s*,\s*"([^"]+)"\s*,\s*DisableHLEFlags::(\w+)\s*\}',text) if flag in flags}
