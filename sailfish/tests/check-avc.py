# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the Annex B stream from avc-device using FFmpeg."""
import subprocess
import sys
from pathlib import Path

stream = Path(sys.argv[1]).read_bytes()
# Each fresh encoder supplies SPS/PPS and a new IDR.
starts = []
for i in range(3, len(stream)):
    if stream[i] & 31 == 7 and stream[i-3:i] == b'\0\0\1':
        starts.append(i-4 if i >= 4 and stream[i-4] == 0 else i-3)
if len(starts) != 4:
    sys.exit(f'Expected four SPS units, found {len(starts)}')
for w, h, data in [(1280, 720, stream[:starts[2]]), (1920, 1080, stream[starts[2]:])]:
    raw = subprocess.check_output(['ffmpeg', '-v', 'error', '-xerror', '-f', 'h264',
                                   '-i', '-', '-vsync', '0', '-pix_fmt', 'yuv420p',
                                   '-f', 'rawvideo', '-'], input=data)
    plane = w*h
    size = plane*3//2
    if len(raw) != 62*size:
        sys.exit(f'{h}p unexpected decoded length {len(raw)}')
    for frame in range(62):
        pos = frame * size
        for row in (8, h//2, h-9):
            y = pos + row*w
            samples = (raw[y+frame*16+64], raw[y+w-16], raw[pos+plane+row*w//4],
                       raw[pos+plane+plane//4+row*w//4])
            if any(abs(a-b) > 8 for a, b in zip(samples, (196, 48, 88, 168))):
                sys.exit(f'{h}p frame {frame} row {row} unexpected Y/Y/U/V {samples}')
    print(f'{h}p 62 frames decoded, motion and chroma OK')
