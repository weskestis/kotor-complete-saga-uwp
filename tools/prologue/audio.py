# SPDX-License-Identifier: GPL-3.0-or-later
"""Make a private, directly playable K1A audio bank from an installed PC copy."""
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from io import BytesIO
import hashlib
import struct
import subprocess
import wave
import zlib

from readk import game, getref


def table_entry(table, row):
    """Resolve the GIT's index in the packed 2DA music/ambience tables."""
    raw = getref(table, 2017)
    assert raw.startswith(b'2DA V2.b\n')
    pos = raw.index(0)
    columns = raw[9:pos].decode('ascii').strip().lower().split('\t')
    n = struct.unpack_from('<I', raw, pos + 1)[0]
    pos += 5
    assert 0 <= row < n
    for _ in range(n):
        pos = raw.index(9, pos) + 1
    resource = row * len(columns) + columns.index('resource')
    offset = struct.unpack_from('<H', raw, pos + resource * 2)[0]
    index = pos + n * 2 * len(columns) + 2 + offset
    return raw[index:raw.index(0, index)].decode('ascii').lower()


def decode(pair):
    key, raw = pair
    # K1 Windows music and dialogue masquerade as empty 8-bit WAVs.
    # Other cues hide a stereo IMA ADPCM WAV behind 3 silent MP3 packets.
    kind = 'wav'
    if raw[:8] == b'RIFF\x32\0\0\0' and raw[50:58] == b'data\0\0\0\0':
        raw = raw[58:]
        kind = 'mp3'
    elif raw[470:474] == b'RIFF' and raw[478:482] == b'WAVE':
        raw = raw[470:]
    elif raw[:4] != b'RIFF':
        raise ValueError(f'Unknown K1 container for {key}')
    # Preserve channel count and rate, use signed 16-bit PCM on the Xbox.
    cmd = ['ffmpeg', '-v', 'error', '-nostdin', '-xerror', '-f', kind,
           '-i', 'pipe:0', '-map', '0:a:0', '-map_metadata', '-1', '-c:a', 'pcm_s16le',
           '-threads', '1', '-f', 'wav', 'pipe:1']
    data = subprocess.run(cmd, input=raw, stdout=subprocess.PIPE, check=True).stdout
    with wave.open(BytesIO(data)) as wav:
        channels, width, rate = wav.getparams()[:3]
        pcm = wav.readframes(wav.getnframes())
    assert 8000 <= rate <= 48000 and channels in (1, 2) and width == 2
    assert len(pcm) % (channels * width) == 0 and len(pcm) > 500
    assert len(key) <= 16 and key.isascii() and key.replace('_', '').isalnum()
    assert any(pcm), key
    return (key, rate, channels, pcm)


effects = {
    'door': 'dr_lsi01_open', 'loot': 'pl_footlkr_open', 'medpack': 'gui_inject',
    'attack': 'cb_sh_blast1', 'melee': 'cb_sw_blade1', 'hurt': 'cb_ht_blastclth1',
    'death': 'n_sithsoldr_dead', 'grenade': 'cb_gr_fragment', 'droid': 'cs_droidactive',
    'level': 'gui_level', 'select': 'gui_button', 'locked': 'pl_doorstuck',
    'step1': 'fs_metal1', 'step2': 'fs_metal2', 'step3': 'fs_metal3',
    'equip': 'gui_invselect', 'enemy': 'cb_sh_medbl1', 'hit': 'n_sithsoldr_hit1',
    'quest': 'gui_quest', 'hack': 'gui_lockpick', 'saber': 'cb_ls_clash1',
    'explode': 'cs_conduitexpl', 'unlock': 'gui_complete', 'pickup': 'gui_invadd'
}


def clips():
    from story import A, B, Module, voice
    taris = Module("tar_m02af")
    paths = {p.stem.lower(): p for p in (game / 'streamwaves').rglob('*')
             if p.suffix.lower() == '.wav'}
    voices = set()
    for area in A, B, taris:
        for name, kind in area.res:
            if kind != 2029 or (area == taris and name != 'tar02_carth022'):
                continue
            for line in area.get(name, kind)['entrylist']:
                ref = voice(line)
                if ref and line['text'].strip():
                    voices.add(ref)
    assert {'nm01aatras02000_', 'nm01aacart01012_'}.issubset(voices)
    print(f'{len(voices)} dialogue clips, {len(effects)} effects')
    for mod, prefix in [(A, ''), (taris, 'tar_')]:
        area = mod.git['areaproperties']
        for cue, source in [('ambient', 'ambientsndday'), ('explore', 'musicday'), ('battle', 'musicbattle')]:
            ref = table_entry('ambientsound' if cue == 'ambient' else 'ambientmusic', area[source])
            print(prefix + cue, ref)
            yield prefix + cue, (game / 'streammusic' / (ref + '.wav')).read_bytes()
    for cue, ref in effects.items():
        yield cue, getref(ref, 4)
    for ref in sorted(voices):
        yield ref, paths[ref].read_bytes()


def build():
    with ThreadPoolExecutor(max_workers=4) as pool:
        decoded = list(pool.map(decode, clips()))
    assert len(set(x[0] for x in decoded)) == len(decoded)
    directory = bytearray()
    payload = bytearray()
    totals = Counter()
    for key, hz, channels, pcm in decoded:
        directory += struct.pack('<16sIII', key.encode('ascii'), hz, channels, len(pcm))
        payload += pcm
        totals[(hz, channels)] += len(pcm) / (2 * hz * channels)
    checksum = zlib.adler32(payload, zlib.adler32(directory))
    header = struct.pack('<4sIII', b'K1A1', len(decoded), len(payload), checksum)
    print(f'{len(decoded)} total clips, aggregate seconds by rate/channels:', totals)
    return header + directory + payload
