#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline structural check of an extracted English GOG KOTOR I installation.

Run python tools/verify_game.py GAME_DIRECTORY. Reads the base files without using
mods, executing game code, or emitting dialogue. A pass is not a playthrough.
"""
import argparse
from collections import Counter, deque
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import sys

MIB = 1024 * 1024
NCS, DLG, UTC = 2010, 2029, 2027
GFF = {2012: 'ARE', 2014: 'IFO', 2023: 'GIT', 2025: 'UTI', UTC: 'UTC',
       DLG: 'DLG', 2032: 'UTT', 2035: 'UTS', 2038: 'FAC', 2040: 'UTE',
       2042: 'UTD', 2044: 'UTP', 2051: 'UTM', 2056: 'JRL', 2058: 'UTW', 3003: 'PTH'}


def require(test, message):
    if not test:
        raise ValueError(message)


def span(size, off, n, label):
    require(0 <= off <= size and 0 <= n <= size - off, f'Invalid {label} range')
    return off + n


def read(f, off, n, bound):
    span(bound, off, n, f.name)
    require(n <= 32 * MIB, 'Unexpectedly large index or record')
    f.seek(off)
    buf = f.read(n)
    require(len(buf) == n, 'Truncated record')
    return buf


def load(path, limit):
    n = path.stat().st_size
    require(0 < n <= limit, f'Invalid size of {path.name}')
    with path.open('rb') as f:
        return read(f, 0, n, n)


def directory(root, sub, ext):
    folder = root / sub
    require(folder.is_dir() and not folder.is_symlink(), f'Invalid {sub} directory')
    paths = {}
    for p in folder.iterdir():
        if p.suffix.lower() == ext:
            k = p.stem.lower()
            require(p.is_file() and not p.is_symlink() and k not in paths, f'Ambiguous {sub} resource')
            paths[k] = p
    return paths


def name(raw):
    return raw.split(b'\0', 1)[0].decode('ascii').lower()


def check_ncs(data):
    require(len(data) >= 15 and data[:9] == b'NCS V1.0B'
            and struct.unpack_from('>I', data, 9)[0] == len(data), 'Invalid NCS signature or byte count')


def check_binaries(root):
    # Match the launcher's English GOG 1.03 build checks.
    for fn, expected in (
        ('swkotor.exe', '9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435'),
        ('Mss32.dll', '858d6066bab4445f56c2d1713f16bfa742fb43a149c6afcb83460efe5bdec7da'),
        ('binkw32.dll', '2d0ae23a6175dc7b635c402a5e7e9542e923c0d1c376a8c5ef876ca0d5959d23'),
    ):
        require(sha256(load(root / fn, 8 * MIB)).hexdigest() == expected, f'Wrong build of {fn}')


def read_key(root):
    data = load(root / 'chitin.key', 8 * MIB)
    magic, count, nkeys, table, index = struct.unpack_from('<8s4I', data)
    require(magic == b'KEY V1  ' and 26 <= count <= 128 and 25836 <= nkeys <= 100000,
            'Invalid or incomplete KOTOR I KEY')
    require(64 <= table and table + 12 * count <= index, 'Overlapping KEY tables')
    span(len(data), index, 22 * nkeys, 'KEY resources')
    paths = directory(root, 'data', '.bif')
    records = {}
    actions = None
    for i in range(count):
        length, off, size, _ = struct.unpack_from('<IIHH', data, table + i * 12)
        span(index, off, size, 'KEY filename')
        filename = name(data[off:off+size]).replace('\\', '/')
        # Only resolve a single local file. Never open an arbitrary KEY path.
        match = re.fullmatch(r'data/([a-z0-9_-]+)\.bif', filename)
        require(match and match[1] in paths, 'Missing or invalid indexed BIF')
        path = paths.pop(match[1])
        require(length == path.stat().st_size, f'Wrong BIF size: {path.name}')
        with path.open('rb') as f:
            sig, total, fixed, pos = struct.unpack('<8sIII', read(f, 0, 20, length))
            require(sig == b'BIFFV1  ' and not fixed and pos >= 20 and total <= nkeys - len(records),
                    f'Invalid BIF header: {path.name}')
            raw = read(f, pos, total * 16, length)
            cursor = pos + len(raw)
            for j, (rid, start, n, kind) in enumerate(struct.iter_unpack('<4I', raw)):
                # The original game includes zero-length MDX placeholders.
                require(rid == (i << 20) + j and start >= cursor and (n or kind == 3008),
                        f'Invalid BIF record: {path.name}')
                cursor = span(length, start, n, 'BIF payload')
                if kind == NCS:
                    check_ncs(read(f, start, n, length))
                records[rid] = (kind, path, start, n)
    require(len(records) == nkeys, 'KEY and BIF resource counts differ')
    kinds, scripts = Counter(), set()
    for i in range(nkeys):
        key, kind, rid = struct.unpack_from('<16sHI', data, index + 22 * i)
        require(rid in records, 'Duplicate or unresolved KEY reference')
        typ, path, start, n = records.pop(rid)
        res = name(key)
        require(res and kind == typ, 'Invalid KEY type or name')
        kinds[kind] += 1
        if kind == NCS:
            scripts.add(res)
        if kind == 2009 and res == 'nwscript':
            require(actions is None and n <= MIB, 'Invalid action table')
            with path.open('rb') as f:
                src = read(f, start, n, path.stat().st_size).decode('latin1')
            # NCS action numbers are declaration indices in this game's own NWScript API.
            src = re.sub(r'/\*.*?\*/|//[^\r\n]*', '', src, flags=re.S)
            actions = re.findall(r'(?m)^\s*\w+\s+(\w+)\s*\(', src)
    require(actions and len(actions) == 772 and actions[574] == 'AddPartyMember'
            and actions[697] == 'AddAvailableNPCByTemplate' and actions[712] == 'ShowPartySelectionGUI',
            'Unexpected KOTOR I script action table')
    require(kinds[2002] == kinds[3008] >= 2832, 'Missing model resources')
    return dict(bifs=count, resources=nkeys, models=kinds[2002], scripts=kinds[NCS]), scripts, actions


def read_tlk(root):
    data = load(root / 'dialog.tlk', 32 * MIB)
    sig, language, total, base = struct.unpack_from('<8sIII', data)
    require(sig == b'TLK V3.0' and language == 0 and total >= 49265
            and 20 + 40 * total <= base <= len(data), 'Invalid English KOTOR I TLK')
    for i in range(total):
        start, n = struct.unpack_from('<II', data, 20 + 40*i + 28)
        span(len(data), base + start, n, 'TLK text')
    return total


def check_media(root):
    packs = directory(root, 'TexturePacks', '.erf')
    counts = {}
    for suffix, expected in [('gui', 1571), ('tpa', 3294), ('tpb', 3294), ('tpc', 3294)]:
        path = packs['swpc_tex_' + suffix]
        length = path.stat().st_size
        with path.open('rb') as f:
            sig, _, _, total, _, ko, ro = struct.unpack('<8s6I', read(f, 0, 32, length))
            require(sig == b'ERF V1.0' and expected <= total <= 10000 and 160 <= ko
                    and ko + 24 * total <= ro, f'Invalid {suffix} texture pack')
            keys = read(f, ko, total * 24, length)
            offsets = read(f, ro, total * 8, length)
            for j, (_, rid, typ, _) in enumerate(struct.iter_unpack('<16sIHH', keys)):
                require(rid == j and typ in (3007, 2022), 'Invalid texture record')
                offset, size = struct.unpack_from('<II', offsets, j * 8)
                require(size and offset >= ro + len(offsets), 'Missing texture payload')
                span(length, offset, size, 'texture')
            counts[suffix] = total
    movies = directory(root, 'movies', '.bik')
    require(len(movies) >= 63 and {'01a', '01c', '01f', '55', '56'} <= movies.keys(),
            'Missing campaign movies')
    for p in movies.values():
        with p.open('rb') as f:
            sig, n = struct.unpack('<4sI', f.read(8))
            require(sig == b'BIKi' and n + 8 == p.stat().st_size, f'Bad Bink file: {p.name}')
    return dict(textures=counts, movies=len(movies))


def sections(data, kind):
    require(kind in GFF and data[:8] == (GFF[kind] + ' V3.2').encode(), 'Invalid GFF type')
    require(len(data) >= 56, 'Truncated GFF')
    result, cursor = [], 56
    for (start, count), width in zip(struct.iter_unpack('<II', data[8:56]), (12, 12, 16, 1, 1, 1)):
        require(start >= cursor, 'Overlapping GFF sections')
        cursor = span(len(data), start, count * width, 'GFF section')
        result.append(memoryview(data)[start:cursor])
    require(len(result[0]) >= 12, 'Missing GFF root')
    return result


def read_rim(path, counts):
    data = load(path, 16 * MIB)
    sig, _, n, pos = struct.unpack_from('<8sIII', data)
    require(sig == b'RIM V1.0' and pos >= 20 and 0 < n <= 10000, f'Invalid RIM: {path.name}')
    cursor = span(len(data), pos, n * 32, 'RIM table')
    resources = {}
    for j in range(n):
        ref, kind, idx, start, size = struct.unpack_from('<16sIIII', data, pos + j * 32)
        key = (name(ref), kind)
        require(key[0] and key not in resources and idx == j and start >= cursor,
                f'Invalid entry in {path.name}')
        cursor = span(len(data), start, size, path.name)
        record = data[start:cursor]
        if kind == NCS:
            check_ncs(record)
        else:
            sections(record, kind)
        resources[key] = record
        counts[kind] += 1
    return resources


def trask_dialogue(record, script_names, strings):
    """Read the actual DLG graph. Edges are structural, not evaluated checks."""
    structs, fields, labels, payload, offsets, links = sections(record, DLG)
    require(len(record) <= MIB and len(structs) <= 12000, 'Unexpected Trask dialogue size')
    seen_fields = set()
    rows = []
    for _, pos, n in struct.iter_unpack('<III', structs):
        require(0 <= n <= 128, 'Invalid GFF field count')
        ids = [pos] if n == 1 else struct.unpack_from(f'<{n}I', offsets, pos)
        row = {}
        for idx in ids:
            require(idx not in seen_fields, 'Duplicate GFF field')
            seen_fields.add(idx)
            typ, label, val = struct.unpack_from('<III', fields, 12 * idx)
            key = name(struct.unpack_from('<16s', labels, 16 * label)[0])
            require(key and key not in row, 'Duplicate GFF label')
            if key in ('entrylist', 'replylist', 'startinglist', 'entrieslist', 'replieslist'):
                require(typ == 15, 'Invalid DLG list type')
                size, = struct.unpack_from('<I', links, val)
                require(size <= len(structs) // 12, 'Excessive DLG link count')
                row[key] = struct.unpack_from(f'<{size}I', links, val + 4)
                require(all(i < len(structs)//12 for i in row[key]), 'Invalid DLG struct reference')
            elif key in ('script', 'active', 'endconversation', 'endconverabort'):
                require(typ == 11, 'Invalid DLG script field')
                size = payload[val]
                require(size <= 16, 'Excessive script reference length')
                end = span(len(payload), val + 1, size, 'script reference')
                res = name(bytes(payload[val + 1:end]))
                row[key] = res
            elif key == 'index':
                require(typ == 4, 'Invalid DLG link')
                row[key] = val
            elif key == 'text':
                require(typ == 12, 'Invalid DLG text field')
                size, string_id, _ = struct.unpack_from('<III', payload, val)
                span(len(payload), val+4, size, 'localized string')
                require(size >= 8 and (string_id == 0xffffffff or string_id < strings),
                        'Invalid TLK reference')
                row[key] = string_id
        rows.append(row)
    root = rows[0]
    entries, replies = root['entrylist'], root['replylist']
    queue = deque((False, rows[s]['index']) for s in root['startinglist'])
    visited, choices = set(), []
    while queue:
        reply, i = queue.popleft()
        if (reply, i) in visited:
            continue
        visited.add((reply, i))
        group, edge = (replies, 'entrieslist') if reply else (entries, 'replieslist')
        node = rows[group[i]]
        if reply and node['script'] == 'k_pend_traskdl29':
            choices.append((i, node['text']))
        queue.extend((not reply, rows[link]['index']) for link in node[edge])
    require((59, 48349) in choices, 'Missing party reply or action link')
    refs = {v for row in rows for k, v in row.items() if k in ('active', 'script') and v}
    # Stock reply 45 also names a hook that exists only in the second
    # ship module. Report that separately without claiming runtime resolution.
    missing = refs - script_names
    require(missing <= {'k_pend_carth11'}, 'Unresolved Trask script reference')
    return dict(outside_opening_module=sorted(missing), entries=len(entries), replies=len(replies), unique_scripts=len(refs),
                linked_replies=sorted(i for i, _ in choices), party_reply=59, tlk=48349)


def decode_hooks(data, actions):
    """Linear instruction decoding for the two opening scripts, not a VM.

    Restrict fixed operand widths to the opcode/qualifier pairs present in
    these scripts. This prevents mistaking a constant or string for ACTION.
    """
    check_ncs(data)
    widths = {
        (1, 1): 6, (2, 3): 0, (2, 5): 0, (2, 6): 0, (3, 1): 6,
        (4, 3): 4, (4, 4): 4, (4, 6): 4, (5, 0): 3, (11, 32): 0,
        (25, 3): 0, (27, 0): 4, (29, 0): 4, (30, 0): 4, (31, 0): 4,
        (32, 0): 0, (39, 1): 6, (42, 0): 0, (43, 0): 0, (44, 16): 8,
    }
    require(len(data) < 65536, 'Unexpected opening script size')
    at, program, targets = 13, {}, set()
    while at < len(data):
        op, typ = struct.unpack_from('BB', data, at)
        if (op, typ) == (4, 5):
            size, = struct.unpack_from('>H', data, at + 2)
            end = span(len(data), at + 4, size, 'NCS literal')
            val = data[at + 4:end].decode('ascii')
        else:
            require((op, typ) in widths, 'Unexpected instruction in opening script')
            end = span(len(data), at + 2, widths[op, typ], 'NCS operand')
            val = None
            if op == 5:
                idx, argc = struct.unpack_from('>HB', data, at + 2)
                require(idx < len(actions), 'Out-of-range NCS action')
                val = (actions[idx], argc)
            elif op == 4 and typ == 3:
                val, = struct.unpack_from('>i', data, at + 2)
            elif op in (29, 30, 31):
                val = at + struct.unpack_from('>i', data, at + 2)[0]
                targets.add(val)
            elif op == 44:
                targets.add(at + typ)
        program[at] = (op, val)
        at = end
    require(targets <= program.keys(), 'Invalid NCS branch target')
    return program


def check_opening(module, scripts, actions, strings):
    require(('end_trask', UTC) in module, 'Missing Trask creature template')
    refs = scripts | {nm for nm, kind in module if kind == NCS}
    result = trask_dialogue(module['end_trask01', DLG], refs, strings)
    code = decode_hooks(module['k_pend_traskdl29', NCS], actions)
    reset = decode_hooks(module['k_pend_reset', NCS], actions)
    instructions = list(code.values())
    calls = [val[0] for op, val in instructions if op == 5]
    add = instructions.index((5, ('AddAvailableNPCByTemplate', 2)))
    show = instructions.index((5, ('ShowPartySelectionGUI', 3)))
    require(add >= 2 and instructions[add-2:add] == [(4, 'end_trask'), (4, 0)],
            'Unexpected NPC template or party slot')
    require(show > add and instructions[show-3:show] == [(4, -1), (4, 0), (4, 'k_pend_reset')],
            'Unexpected party selection callback')
    require((5, ('IsAvailableCreature', 1)) in instructions[:add] and 'DelayCommand' in calls,
            'Missing availability check or delayed action')
    result.update(hook='k_pend_traskdl29', hook_instructions=len(instructions),
                  hook_actions=calls, callback='k_pend_reset',
                  callback_actions=[val[0] for op, val in reset.values() if op == 5],
                  direct_AddPartyMember='AddPartyMember' in calls)
    return result


def verify(root):
    root = Path(root)
    for f in ('dialog.tlk', 'chitin.key', 'swkotor.exe', 'Mss32.dll', 'binkw32.dll'):
        require(not (root / f).is_symlink() and (root / f).is_file(), f'Missing {f}')
    check_binaries(root)
    index, scripts, actions = read_key(root)
    strings = read_tlk(root)
    media = check_media(root)
    paths = directory(root, 'modules', '.rim')
    base = {nm for nm in paths if not nm.endswith('_s')}
    require(len(base) >= 117 and paths.keys() == base | {nm + '_s' for nm in base},
            'Incomplete module pairs')
    require({'end_m01aa', 'end_m01ab', 'tar_m02af', 'sta_m45aa', 'sta_m45ab', 'sta_m45ac',
             'sta_m45ad'} <= base, 'Missing opening, transition, or Star Forge module')
    counts = Counter()
    for nm in sorted(base):
        area = read_rim(paths[nm], counts)
        require(len(area) == 3 and {typ for _, typ in area} == {2012, 2014, 2023},
                f'Invalid ARE / IFO / GIT set for {nm}')
        mod = read_rim(paths[nm + '_s'], counts)
        if nm == 'end_m01aa':
            opening = check_opening(mod, scripts, actions, strings)
        elif nm == 'end_m01ab':
            require(all((hook, NCS) in mod for hook in opening['outside_opening_module']),
                    'Missing second-module script reference')
        elif nm == 'sta_m45ad':
            require(('k_sta_darthmalak', DLG) in mod and ('sta_45darthmalak', UTC) in mod,
                    'Missing final encounter data')
    require(counts[NCS] >= 10863 and counts[DLG] >= 1135, 'Incomplete campaign resources')
    return dict(scope='Static base-data checks only. No gameplay or script execution.',
                key=index, talk_table=strings, media=media, module_pairs=len(base),
                module_resources=sum(counts.values()), module_scripts=counts[NCS],
                module_dialogues=counts[DLG], trask=opening)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('game', type=Path, help='folder containing chitin.key and swkotor.exe')
    try:
        result = verify(cli.parse_args().game)
    except (OSError, ValueError, LookupError, struct.error) as exc:
        print(f'Validation failed: {exc}', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
