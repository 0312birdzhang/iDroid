# SPDX-License-Identifier: GPL-3.0-or-later
"""Run beside the extracted Android GPU host and its libraries on Sailfish."""
import os
import socket
import struct
import subprocess
import time
import uuid

name = 'idroid.test.' + uuid.uuid4().hex
path = os.getcwd()
env = dict(os.environ, LD_LIBRARY_PATH=path, LD_PRELOAD=path + '/libidroid_refresh.so',
           TMPDIR=path, XDG_CACHE_HOME=path)
host = subprocess.Popen(['./libgpuhost.so', '--surface-ram', '256', '@' + name], env=env)
try:
    with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as sock:
        sock.settimeout(5)
        for attempt in range(150):
            try:
                sock.connect('\0' + name)
                break
            except ConnectionRefusedError:
                if host.poll() is not None or attempt == 149:
                    raise
                time.sleep(.1)

        def request(op, *args):
            # Request/Reply layout in kernel/gpu_link.h.
            sock.send(struct.pack('<IIQQIIIIQ16Q', 0x4b4c4749, op, 0, 0, 0, len(args), 0, 0, 0,
                                  *args, *([0] * (16 - len(args)))))
            packet = sock.recv(65712)
            status, _, size = struct.unpack_from('<III', packet)
            assert len(packet) == 176 + size
            print('op', op, hex(status))
            return status, packet[176:]

        status, record = request(1)
        assert not status and struct.unpack_from('<II', record) == (0x56444749, 3)
        assert request(16, 1, 1, 2, 2, 10)[0] == 0xe00002c2
        assert request(16, 1, 1, 2, 3, 10)[0] == 0xe00002d8
        assert request(13, 1, 1)[0] == 0
finally:
    host.terminate()
    try:
        host.wait(3)
    except subprocess.TimeoutExpired:
        host.kill()
        host.wait()
