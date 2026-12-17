# SPDX-License-Identifier: GPL-3.0-or-later
#!/usr/bin/env python3
"""Convert user-supplied K1 Bink clips to seekable JPEG frames and stereo PCM.

This is an offline packer only. FFmpeg and ffprobe must be on PATH. Movies are
stored with the rest of the player's data, separate from the Xbox executable.
"""
import json
from fractions import Fraction
from pathlib import Path
import struct
import subprocess
import zlib

RATE = 32000
CLIPS = ("01a", "01c", "01f")
ROOT = Path(__file__).resolve().parent


def movie(path, quality):
    probe = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-show_streams", "-of", "json", str(path)
    ]))["streams"]
    video = next(s for s in probe if s["codec_type"] == "video")
    audio = next(s for s in probe if s["codec_type"] == "audio")
    fps = Fraction(video["r_frame_rate"])
    width, height = video["width"], video["height"]
    if max(width, height) > 1920 or height > 1080 or not 10 <= fps <= 60:
        raise ValueError(f"Unsupported format in {path}")
    if video.get("start_pts", 0) != 0 or audio.get("start_pts", 0) != 0:
        raise ValueError(f"Nonzero A/V offset in {path}")

    def transcode(*args):
        return subprocess.check_output(["ffmpeg", "-v", "error", "-xerror",
            "-nostdin", "-threads", "3", "-i", str(path), *args, "pipe:1"])

    jpegs = transcode("-map", "0:v:0", "-an", "-c:v", "mjpeg", "-threads", "3",
        "-pix_fmt", "yuvj420p", "-q:v", str(quality), "-fps_mode", "passthrough", "-f", "mjpeg")
    pcm = transcode("-map", "0:a:0", "-vn", "-ar", str(RATE), "-ac", "2", "-f", "s16le")
    sizes, cursor = [], 0
    while cursor < len(jpegs):
        if jpegs[cursor:cursor+2] != b"\xff\xd8":
            raise ValueError(f"Missing JPEG SOI at {cursor}")
        end = jpegs.index(b"\xff\xd9", cursor) + 2
        sizes.append(end - cursor)
        cursor = end
    count = len(sizes)
    if count != round(video["duration_ts"] * Fraction(video["time_base"]) * fps):
        raise ValueError(f"Frame count mismatch in {path}")
    samples = round(count * RATE / fps)
    if abs(len(pcm) // 4 - samples) > RATE // 4:
        raise ValueError(f"Unexpected audio duration in {path}")
    # Bink may pad the final compressed audio packet out to a block boundary.
    pcm = pcm[:samples * 4].ljust(samples * 4, b"\0")
    header = struct.pack("<4s7I", b"KMV1", width, height, fps.numerator, fps.denominator,
                         count, RATE, samples)
    body = header + struct.pack(f"<{count}I", *sizes) + pcm + jpegs
    print(f"{path.stem}: {count} frames, {width}x{height} at {fps} fps, {samples} stereo pairs, "
          f"{len(body) + 4:,} bytes")
    return body + struct.pack("<I", zlib.crc32(body))
