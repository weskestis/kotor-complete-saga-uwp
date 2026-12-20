#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Decode a private KOTOR I install in place. Requires PyAV, no exported media."""
import argparse
import collections
import io
import json
from pathlib import Path
import struct

import av


def check_file(path):
    data = path.read_bytes()
    expected = 0
    if data.startswith(b'BIK'):
        expected = struct.unpack_from('<I', data, 8)[0]
        fmt = 'bink'
    elif data[:4] == b'RIFF' and data[50:58] == b'data\0\0\0\0':
        # 58-byte empty WAV wrapper, then a compressed stream.
        fmt, data = 'mp3', data[58:]
    elif data[470:474] == b'RIFF':
        # These sound effects carry a short dummy MPEG prefix.
        fmt, data = 'wav', data[470:]
    elif data[:4] == b'RIFF':
        fmt = 'wav'
    else:
        raise ValueError('unrecognized container')
    frames = samples = 0
    with av.open(io.BytesIO(data), format=fmt) as media:
        audio = len(media.streams.audio)
        for frame in media.decode():
            if frame.is_corrupt:
                raise ValueError('decoder flagged a corrupt frame')
            if isinstance(frame, av.VideoFrame):
                frames += 1
            else:
                samples += frame.samples
        if frames != expected or (audio and not samples) or not (frames or samples):
            raise ValueError(f'{frames}/{expected} video frames, {samples} audio samples')
    return frames, samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    args = parser.parse_args()
    issues, totals = {}, {}
    for directory in ('movies', 'streammusic', 'streamsounds', 'streamwaves'):
        counter = collections.Counter()
        for path in sorted((args.root / directory).rglob('*')):
            if not path.is_file() or path.suffix.lower() not in ('.bik', '.wav'):
                continue
            counter['files'] += 1
            try:
                frames, samples = check_file(path)
            except (ValueError, OSError, av.error.FFmpegError, struct.error) as exc:
                issues[path.relative_to(args.root).as_posix()] = str(exc)
                counter['failed'] += 1
            else:
                counter['decoded'] += 1
                counter['frames'] += frames
                counter['samples'] += samples
        if not counter['files']:
            issues[directory] = 'no matching files'
        totals[directory] = counter
    print(json.dumps(dict(totals=totals, issues=issues), indent=2))
    return int(bool(issues))


if __name__ == '__main__':
    raise SystemExit(main())
