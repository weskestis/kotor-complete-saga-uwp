# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare the opening chapter locally from an installed English PC copy."""
import argparse
import hashlib
import os
from pathlib import Path
import zipfile


def collect():
    import actors
    import audio
    import movie
    import story
    from readk import game, getref

    rooms, textures = Path(__file__).with_name('resources.txt').read_text().splitlines()
    rooms = rooms.split()
    for room in rooms:
        for code, ext in [(2002, 'mdl'), (3008, 'mdx'), (2016, 'wok')]:
            if room == 'm01aa_07b' and ext == 'wok':
                continue
            yield f'Rooms/{room}.{ext}', getref(room, code)

    # Both ship sections share one coordinate space. Drop the duplicate
    # geometry and inaccessible transition caps at the starboard doorway.
    offsets = {}
    for section in ('m01aa', 'm01ab'):
        for line in getref(section, 3000).decode('latin1').splitlines():
            cols = line.split()
            if len(cols) == 4 and cols[0].lower() in rooms:
                offsets[cols[0].lower()] = ' '.join(cols[1:])
    if len(offsets) != 18:
        raise ValueError('Unexpected Endar Spire layout')
    lines = ['beginlayout', f'roomcount {len(offsets)}']
    lines += [f'{key} {value}' for key, value in sorted(offsets.items())]
    lines += ['trackcount 0', 'obstaclecount 0', 'doorhookcount 0', 'donelayout', '']
    yield 'Rooms/endar_spire.lyt', '\r\n'.join(lines).encode('ascii')
    yield 'Rooms/m02af.lyt', getref('m02af', 3000)

    sources = actors.texture_map()
    extras = actors.actor_files()
    for name in textures.split():
        path, offset, size, code = sources[name]
        key = 'TexturePacks/' + name + ('.tpc' if code == 3007 else '.tga')
        if key not in extras:
            with path.open('rb') as f:
                f.seek(offset)
                yield key, f.read(size)
    yield from extras.items()
    yield 'Data/campaign.k1s', story.build().encode('ascii')
    yield 'Data/endar.k1a', audio.build()
    for name in movie.CLIPS:
        yield name + '.kmv', movie.movie(game / 'movies' / (name + '.bik'), 9)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('output', type=Path, help='New ZIP file outside the repository')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Run without -O so the game data checks are enabled.')
    game = args.game.resolve(strict=True)
    output = args.output.resolve()
    repo = Path(__file__).resolve().parents[2]
    if output.is_relative_to(repo) or output.is_relative_to(game):
        parser.error('Choose a destination outside both the repository and game folder.')
    if output.suffix.lower() != '.zip' or output.exists():
        parser.error('Choose a new ZIP filename.')
    os.environ['KOTOR_GAME_DIR'] = str(game)
    seen = set()
    with zipfile.ZipFile(output, 'x', zipfile.ZIP_STORED, allowZip64=False) as archive:
        for name, data in sorted(collect()):
            if not data or name.lower() in seen or '..' in name or ':' in name or '\\' in name:
                raise ValueError('Invalid or duplicate resource')
            seen.add(name.lower())
            archive.writestr(zipfile.ZipInfo('KOTOR1/' + name, (2026, 12, 16, 0, 0, 0)), data)
    with zipfile.ZipFile(output) as archive:
        if archive.testzip() is not None:
            raise ValueError('Failed ZIP verification')
    print(len(seen), 'resources, SHA-256', hashlib.sha256(output.read_bytes()).hexdigest())


if __name__ == '__main__':
    main()
