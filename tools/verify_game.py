#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline structural check of an extracted English GOG KOTOR I installation.

Reads the base files without using mods, executing code or emitting dialogue.
A pass is not a playthrough. Unresolved names can occur in unused stock data,
other modules or conditionally executed scripts. Review them in context.
"""
import argparse
from collections import Counter, deque
from hashlib import sha256
import json
import math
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


def read_key(root, records_by_name):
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
        require((res, kind) not in records_by_name, 'Duplicate KEY resource name and type')
        records_by_name[res, kind] = (path, start, n)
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


DLG_FIELDS = {'entrylist': 15, 'replylist': 15, 'startinglist': 15, 'entrieslist': 15,
              'replieslist': 15, 'script': 11, 'active': 11, 'endconversation': 11,
              'endconverabort': 11, 'index': 4, 'text': 12}


def rows_of(data, kind, strings):
    """Validate every struct, including disconnected dialogue nodes."""
    structs, fields, labels, payload, offsets, links = sections(data, kind)
    nrows = len(structs) // 12
    require(nrows <= 100000 and len(fields) <= 12 * 500000, 'Excessive GFF table')
    keys = [name(k) for k, in struct.iter_unpack('<16s', labels)]
    rows, seen, links_left = [], bytearray(len(fields) // 12), len(links) // 4
    for _, pos, n in struct.iter_unpack('<III', structs):
        require(n <= min(len(seen), 4096), 'Invalid GFF field count')
        ids = () if not n else (pos,) if n == 1 else struct.unpack_from(f'<{n}I', offsets, pos)
        row = {}
        for idx in ids:
            require(idx < len(seen) and not seen[idx], 'Duplicate or invalid GFF field')
            seen[idx] = 1
            typ, label, val = struct.unpack_from('<III', fields, 12 * idx)
            key = keys[label]
            if kind == DLG:
                require(DLG_FIELDS.get(key, typ) == typ, 'Invalid DLG field type')
            # Several global GOG conversations repeat an identical sound flag.
            duplicate_flag = kind == DLG and typ == 0 and key == 'soundexists' and row.get(key) == val
            require(key and (key not in row or duplicate_flag), 'Invalid or duplicate GFF label')
            if typ == 15:  # list of struct indices
                size, = struct.unpack_from('<I', links, val)
                require(size <= nrows and size < links_left, 'Excessive GFF link count')
                links_left -= size + 1
                val = struct.unpack_from(f'<{size}I', links, val + 4)
                require(all(i < nrows for i in val), 'Invalid GFF list reference')
            elif typ == 14:
                require(val < nrows, 'Invalid GFF struct reference')
            elif typ == 11:  # ResRef
                size = payload[val]
                require(size <= 16, 'Excessive resource reference length')
                end = span(len(payload), val + 1, size, 'resource reference')
                val = name(bytes(payload[val+1:end]))
            elif typ == 12:  # localized string, possibly with inline translations
                size, string_id, count = struct.unpack_from('<III', payload, val)
                end = span(len(payload), val + 4, size, 'localized string')
                require(size >= 8 and count <= (size - 8) // 8, 'Invalid localized string')
                start = val + 12
                for _ in range(count):
                    length, = struct.unpack_from('<I', payload, start + 4)
                    start = span(end, start + 8, length, 'inline string')
                require(start == end, 'Invalid localized string size')
                require(string_id == 0xffffffff or string_id < strings, 'Invalid TLK reference')
                val = string_id
            elif typ in (10, 13):
                size, = struct.unpack_from('<I', payload, val)
                end = span(len(payload), val + 4, size, 'string or blob')
                val = (bytes(payload[val+4:end]).decode('latin1').lower()
                       if key in ('tag', 'linkedto', 'quest') and size <= 1024 else None)
            elif typ in (6, 7, 9, 16, 17):
                span(len(payload), val, {16: 16, 17: 12}.get(typ, 8), 'numeric field')
            else:
                require(typ <= 5 or typ == 8, f'Unknown GFF field type {typ}')
            row[key] = val
        rows.append(row)
    return rows


def dialogue_graph(rows):
    """Resolve entry/reply links, then walk from all starting conditions."""
    root = rows[0]
    groups = root['entrylist'], root['replylist']
    require(len(set(groups[0] + groups[1])) == len(groups[0]) + len(groups[1]),
            'Duplicate dialogue node')
    edges = {}
    for reply, group in enumerate(groups):
        edge = 'entrieslist' if reply else 'replieslist'
        for i, node in enumerate(group):
            children = [rows[x]['index'] for x in rows[node][edge]]
            require(all(isinstance(x, int) and 0 <= x < len(groups[1-reply]) for x in children),
                    'Invalid dialogue node link')
            edges[reply, i] = [(1-reply, child) for child in children]
    queue = deque((0, rows[s]['index']) for s in root['startinglist'])
    visited = set()
    while queue:
        node = queue.popleft()
        require(node in edges, 'Invalid dialogue starting link')
        if node not in visited:
            visited.add(node)
            queue.extend(edges[node])
    return visited, sum(map(len, edges.values())) + len(root['startinglist'])


def trask_dialogue(record, script_names, strings):
    require(len(record) <= MIB, 'Unexpected Trask dialogue size')
    rows = rows_of(record, DLG, strings)
    entries, replies = rows[0]['entrylist'], rows[0]['replylist']
    visited, _ = dialogue_graph(rows)
    choices = [(i, rows[replies[i]]['text']) for reply, i in visited
               if reply and rows[replies[i]]['script'] == 'k_pend_traskdl29']
    require((59, 48349) in choices, 'Missing party reply or action link')
    refs = {v for row in rows for k, v in row.items() if k in ('active', 'script') and v}
    # Stock reply 45 also names a hook that exists only in the second
    # ship module. Report that separately without claiming runtime resolution.
    missing = refs - script_names
    require(missing <= {'k_pend_carth11'}, 'Unresolved Trask script reference')
    return dict(outside_opening_module=sorted(missing), entries=len(entries), replies=len(replies), unique_scripts=len(refs),
                linked_replies=sorted(i for i, _ in choices), party_reply=59, tlk=48349)


# Operand bytes after opcode + qualifier, excluding variable strings and
# comparisons of two structs. Offsets are relative to the opcode itself.
OPERANDS = {1: 6, 3: 6, 4: 4, 5: 3, 27: 4, 29: 4, 30: 4, 31: 4, 33: 6, 35: 4,
            36: 4, 37: 4, 38: 6, 39: 6, 40: 4, 41: 4, 44: 8}


def decode_hooks(data, actions):
    """Walk instructions, verify branch targets and identify API calls. No VM."""
    check_ncs(data)
    require(len(data) <= MIB, 'Unexpected NCS size')
    at, program, targets = 13, {}, set()
    while at < len(data):
        op, typ = struct.unpack_from('BB', data, at)
        if not 1 <= op <= 45:
            raise ValueError(f'Unknown NCS opcode {op} at {at}')
        if op == 4 and typ == 5:
            size, = struct.unpack_from('>H', data, at + 2)
            end = span(len(data), at + 4, size, 'NCS literal')
            val = data[at + 4:end].decode('latin1')
        else:
            n = 2 if op in (11, 12) and typ == 36 else OPERANDS.get(op, 0)
            end = span(len(data), at + 2, n, 'NCS operand')
            val = None
            if op == 5:
                idx, argc = struct.unpack_from('>HB', data, at + 2)
                require(typ == 0 and idx < len(actions), 'Invalid NCS action')
                val = (actions[idx], argc)
            elif op == 4:
                require(typ in (3, 4, 6), 'Invalid NCS constant type')
                if typ == 3:
                    val, = struct.unpack_from('>i', data, at + 2)
            elif op in (29, 30, 31, 37):
                val = at + struct.unpack_from('>i', data, at + 2)[0]
                targets.add(val)
            elif op in (28, 44):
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


def walkmesh(data):
    """Validate room collision arrays. A valid triangle need not be walkable."""
    require(len(data) >= 136 and data[:12] == b'BWM V1.0\x01\0\0\0', 'Invalid WOK header')
    verts, vo, faces, fo, mo = struct.unpack_from('<5I', data, 72)
    cursor = 136
    for off, n in sorted(((vo, verts * 12), (fo, faces * 12), (mo, faces * 4))):
        require(off >= cursor, 'Overlapping WOK tables')
        cursor = span(len(data), off, n, 'WOK table')
    points = memoryview(data)[vo:vo + verts * 12]
    triangles = memoryview(data)[fo:fo + faces * 12]
    require(all(math.isfinite(v) for v, in struct.iter_unpack('<f', points)), 'Invalid WOK vertex')
    require(all(v < verts for v, in struct.iter_unpack('<I', triangles)), 'Invalid WOK face index')
    return faces


def layout(data):
    lines = [row.split() for row in data.decode('latin1').lower().splitlines() if row.strip()]
    for i, tokens in enumerate(lines):
        if tokens[0] == 'roomcount':
            count = int(tokens[1])
            require(0 <= count < len(lines)-i, 'Invalid LYT room count')
            rooms = []
            for row in lines[i+1:i+1+count]:
                require(len(row) == 4 and all(math.isfinite(float(v)) for v in row[1:]),
                        'Invalid LYT room placement')
                rooms.append(row[0])
            return rooms
    raise ValueError('LYT room list missing')


def check_geometry(index):
    counts = Counter()
    for (ref, typ), (path, start, n) in index.items():
        if typ not in (2002, 2016, 3000):
            continue
        with path.open('rb') as f:
            record = read(f, start, min(12, n) if typ == 2002 else n, path.stat().st_size)
        try:
            if typ == 2002:
                marker, size, geometry = struct.unpack('<III', record)
                require(not marker and size >= 196 and (size <= n - 12 or size == n),
                        'Invalid MDL header')
                require((ref, 3008) in index and geometry <= index[ref, 3008][2], 'Incomplete MDX')
                counts['paired_models'] += 1
            elif typ == 2016:
                counts['triangles'] += walkmesh(record)
                counts['walkmeshes'] += 1
            elif typ == 3000:
                counts['layouts'] += 1
                for room in layout(record):
                    if room == '****':  # unused slots in cinematic layouts
                        continue
                    require((room, 2002) in index, f'Missing room model {room}')
                    counts['room_placements'] += 1
        except (LookupError, ValueError, struct.error) as exc:
            raise ValueError(f'{path.name}/{ref}: {exc}') from exc
    return dict(counts)


# World instances reference templates by resource type. A name alone is
# ambiguous, e.g. the same resref can identify both a creature and a script.
INSTANCES = {'creature list': UTC, 'door list': 2042, 'placeable list': 2044,
             'encounter list': 2040, 'soundlist': 2035, 'triggerlist': 2032,
             'storelist': 2051, 'waypointlist': 2058, 'list': 2025}


class Campaign:
    """Check data references without assuming a particular quest state."""

    def __init__(self, modules, globals_, strings, actions):
        self.modules, self.globals = modules, globals_
        self.strings, self.actions = strings, actions
        self.totals, self.unresolved = Counter(), Counter()
        self.tags, self.transitions = {}, []
        self.calls = Counter()
        self.stages, self.journal = {}, []

    def resource(self, module, local, label, res, typ):
        if not res:
            return
        self.totals[label] += 1
        if (res, typ) not in local and (res, typ) not in self.globals:
            self.unresolved[module, label, res] += 1

    def check_script(self, module, data, ref=''):
        code = decode_hooks(data, self.actions)
        self.totals['instructions'] += len(code)
        self.totals['scripts'] += 1
        previous = earlier = None
        for op, val in code.values():
            if op == 5:
                self.calls[val[0]] += 1
                # Only resolved literals immediately preceding the call.
                # Module names computed at runtime cannot be inferred here.
                if val[0] == 'StartNewModule' and isinstance(previous, str) and previous:
                    self.transitions.append((module, previous.lower(), ref, 'script'))
                if val[0] == 'AddJournalQuestEntry' and isinstance(previous, str) and isinstance(earlier, int):
                    self.journal.append((module, previous.lower(), earlier, 'script'))
            earlier, previous = previous, val if op == 4 else None

    def check_area(self, module, rows, local):
        self.tags[module] = {r['tag'] for r in rows if r.get('tag')}
        for group, typ in INSTANCES.items():
            for entry in rows[0].get(group, ()):
                row = rows[entry]
                field = 'resref' if group == 'storelist' else 'templateresref'
                ref = row[field]
                require(ref and ((ref, typ) in local or (ref, typ) in self.globals),
                        f'Missing instance template {ref}.{GFF[typ]}')
                self.totals['instance_templates'] += 1
                if row.get('linkedtomodule') and row.get('linkedtoflags'):
                    self.transitions.append((module, row['linkedtomodule'], row.get('linkedto', ''), 'area'))

    def check(self, module, local, ref, kind, data):
        if kind == NCS:
            self.check_script(module, data, ref)
            return
        if kind not in GFF:
            return
        rows = rows_of(data, kind, self.strings)
        self.totals['structured_files'] += 1
        if kind == 2014:
            entry = rows[0]['mod_entry_area']
            require((entry, 2012) in local and (entry, 2023) in local and (entry, 3000) in self.globals,
                    'Missing entry area, object list or layout')
        if kind == 2023:
            self.check_area(module, rows, local)
        if kind == 2056:  # Journal categories can be supplied globally or by a module.
            for idx in rows[0]['categories']:
                tag = rows[idx]['tag']
                self.stages.setdefault(tag, set()).update(rows[j]['id'] for j in rows[idx]['entrylist'])
        if kind == DLG:
            for row in rows:
                if row.get('quest'):
                    self.journal.append((module, row['quest'], row['questentry'], 'dialogue'))
            visited, links = dialogue_graph(rows)
            self.totals['dialogues'] += 1
            self.totals['dialogue_links'] += links
            self.totals['dialogue_nodes'] += len(rows[0]['entrylist']) + len(rows[0]['replylist'])
            self.totals['structurally_linked_nodes'] += len(visited)
        for row in rows:
            for key, val in row.items():
                if not isinstance(val, str) or not val or key in ('tag', 'linkedto'):
                    continue
                if key in ('active', 'endconversation', 'endconverabort') or key.startswith(
                        ('on', 'script', 'mod_on')):
                    self.resource(module, local, 'script_hooks', val, NCS)
                elif key in ('inventoryres', 'equippedres'):
                    self.resource(module, local, 'item_refs', val, 2025)
                elif key == 'resref' and kind == 2040:
                    self.resource(module, local, 'encounter_creatures', val, UTC)
                elif key == 'conversation':
                    self.resource(module, local, 'conversation_refs', val, DLG)

    def scan(self, module, resources, local=()):
        for (ref, typ), data in resources:
            try:
                self.check(module, local, ref, typ, data)
            except (LookupError, TypeError, ValueError, struct.error) as exc:
                raise ValueError(f'{module}/{ref}.{GFF.get(typ, "NCS")}: {exc}') from exc

    def result(self, details=False):
        totals, review = self.totals.copy(), self.unresolved.copy()
        for module, tag, stage, origin in self.journal:
            require(tag in self.stages and stage in self.stages[tag],
                    f'Unknown journal entry {tag} {stage} in {module}')
            totals[origin + '_journal_updates'] += 1
        totals['journal_categories'] = len(self.stages)
        totals['journal_stages'] = sum(map(len, self.stages.values()))
        for source, dest, ref, origin in self.transitions:
            totals[origin + '_transitions'] += 1
            if origin == 'area':
                require(dest in self.modules and (not ref or ref in self.tags[dest]),
                        f'Unresolved area transition from {source} to {dest}/{ref}')
            elif dest not in self.modules:
                review[source, 'module_literals', dest] += 1
        result = dict(counts=dict(sorted(totals.items())), action_calls=sum(self.calls.values()),
                      unique_actions=len(self.calls), module_calls=self.calls['StartNewModule'],
                      unresolved_by_type=dict(Counter(k for _, k, _ in review)),
                      unresolved_scope='Distinct module, kind and name. Static matches only. '
                                       'Stock scripts and templates can include unused references.')
        if details:
            result['unresolved'] = [dict(module=m, kind=k, resource=r, count=n)
                                    for (m, k, r), n in sorted(review.items())]
            result['transitions'] = [dict(source=s, destination=d, kind=k, reference=r)
                                     for s, d, r, k in self.transitions]
        return result


def global_records(index):
    for key, (path, start, n) in index.items():
        if key[1] in GFF or key[1] == NCS:
            with path.open('rb') as f:
                yield key, read(f, start, n, path.stat().st_size)


def verify(root, details=False):
    root = Path(root)
    for f in ('dialog.tlk', 'chitin.key', 'swkotor.exe', 'Mss32.dll', 'binkw32.dll'):
        require(not (root / f).is_symlink() and (root / f).is_file(), f'Missing {f}')
    check_binaries(root)
    index_by_name = {}
    index, scripts, actions = read_key(root, index_by_name)
    strings = read_tlk(root)
    geometry = check_geometry(index_by_name)
    media = check_media(root)
    paths = directory(root, 'modules', '.rim')
    base = {nm for nm in paths if not nm.endswith('_s')}
    require(len(base) >= 117 and paths.keys() == base | {nm + '_s' for nm in base},
            'Incomplete module pairs')
    require({'end_m01aa', 'end_m01ab', 'tar_m02af', 'sta_m45aa', 'sta_m45ab', 'sta_m45ac',
             'sta_m45ad'} <= base, 'Missing opening, transition, or Star Forge module')
    campaign = Campaign(base, index_by_name, strings, actions)
    campaign.scan('global', global_records(index_by_name))
    counts = Counter()
    for nm in sorted(base):
        area = read_rim(paths[nm], counts)
        require(len(area) == 3 and {typ for _, typ in area} == {2012, 2014, 2023},
                f'Invalid ARE / IFO / GIT set for {nm}')
        mod = read_rim(paths[nm + '_s'], counts)
        require(area.keys().isdisjoint(mod), f'Overlapping area and module resources in {nm}')
        local = {**area, **mod}
        campaign.scan(nm, local.items(), local)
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
                key=index, geometry=geometry, talk_table=strings, media=media, module_pairs=len(base),
                module_resources=sum(counts.values()), module_scripts=counts[NCS],
                module_dialogues=counts[DLG], trask=opening, campaign=campaign.result(details))


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('game', type=Path, help='folder containing chitin.key and swkotor.exe')
    cli.add_argument('--details', action='store_true', help='include transitions and unmatched resource names')
    args = cli.parse_args()
    try:
        result = verify(args.game, args.details)
    except (OSError, ValueError, LookupError, struct.error) as exc:
        print(f'Validation failed: {exc}', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
