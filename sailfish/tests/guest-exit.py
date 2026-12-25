# SPDX-License-Identifier: GPL-3.0-or-later
"""Smoke-test arm64 ikernel without firmware. Run with python3 on Sailfish."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def image(kind, base):
    # Mach-O 64-bit header, LC_SEGMENT_64 and ARM_THREAD_STATE64 as read by
    # kernel/loader.cpp. A synthetic dylinker immediately calls Darwin exit(42).
    segment = struct.pack('<II16s4Q4I', 0x19, 72, b'__TEXT', base, 16384, 0, 16384, 5, 5, 0, 0)
    thread = struct.pack('<4I256xQ8x', 5, 288, 6, 68, base + 4096)
    header = struct.pack('<8I', 0xfeedfacf, 0x100000c, 0, kind, 2, len(segment + thread), 0, 0)
    # mov x0, #42 / mov x16, #1 / svc #0x80
    code = struct.pack('<3I', 0xd2800540, 0xd2800030, 0xd4001001)
    return ((header + segment + thread).ljust(4096, bytes(1)) + code).ljust(16384, bytes(1))


def main(kernel):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp) / 'root'
        (root / 'usr/lib').mkdir(parents=True)
        scratch = Path(tmp) / 'scratch'
        scratch.mkdir()
        # One synthetic read-only mapping for loader::map_cache_file.
        cache = root / 'System/Cryptexes/OS/System/Library/Caches/com.apple.dyld'
        cache.mkdir(parents=True)
        page = bytearray(16384)
        struct.pack_into('<16sII', page, 0, b'dyld_v1  arm64e', 512, 1)
        struct.pack_into('<QQQII', page, 512, 0x180000000, len(page), 0, 1, 1)
        (cache / 'dyld_shared_cache_arm64e').write_bytes(page)
        for name, kind, base in [('probe', 2, 1 << 32), ('usr/lib/dyld', 7, 0)]:
            path = root / name
            path.write_bytes(image(kind, base))
            path.chmod(0o755)
        result = subprocess.run([os.path.abspath(kernel), '--root', str(root), '--scratch',
                                 str(scratch), '/probe'], cwd=tmp, timeout=15)
        if result.returncode != 42:
            raise SystemExit('Expected guest exit 42, got %d' % result.returncode)
        print('Guest exit(42) passed')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else '/usr/libexec/harbour-guest-panel/ikernel')
