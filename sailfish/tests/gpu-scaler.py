# SPDX-License-Identifier: GPL-3.0-or-later
"""Run beside the extracted Android GPU host and its libraries on Sailfish."""
import argparse
import os
import socket
import struct
import subprocess
import time
import uuid

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--turnip', action='store_true', help='Use the Android KGSL driver and watch small floor')
args = parser.parse_args()
name = 'idroid.test.' + uuid.uuid4().hex
path = os.getcwd()
paths = [path, '/apex/com.android.i18n/lib64', '/vendor/lib64/hw']
env = dict(os.environ, TMPDIR=path, XDG_CACHE_HOME=path)
command = ['./libgpuhost.so', '-v', '--surface-ram', '256']
if args.turnip:
    paths.insert(0, path + '/turnip')
    env['M2V_SMALL_FLOOR'] = '1'
    command.extend(['--mode', '352x430'])
else:
    env['LD_PRELOAD'] = path + '/libidroid_refresh.so'
env['LD_LIBRARY_PATH'] = ':'.join(p for p in paths if os.path.isdir(p))
host = subprocess.Popen(command + ['@' + name], env=env)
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
        if args.turnip:
            with open('/proc/%d/maps' % host.pid) as maps:
                assert path + '/turnip/vulkan.adreno.so' in maps.read(), 'Private Turnip HAL was not loaded'
        assert request(20, 1, 1, 2, 2, 10)[0] == 0xe00002c2
        assert request(20, 1, 1, 2, 3, 10)[0] == 0xe00002d8
        assert request(13, 1, 1)[0] == 0
finally:
    host.terminate()
    try:
        host.wait(3)
    except subprocess.TimeoutExpired:
        host.kill()
        host.wait()
