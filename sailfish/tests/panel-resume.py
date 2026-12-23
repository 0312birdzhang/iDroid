# SPDX-License-Identifier: GPL-3.0-or-later
"""Run on a booted phone with a static guest screen. Pass its panel port."""
import socket
import struct
import sys
import time


def read_frame(stream):
    while True:
        tag, w, h, seq = struct.unpack('<4sIII', stream.read(16))
        if tag in (b'IDPW', b'IDSR'):
            continue
        if tag not in (b'IDBG', b'IDFB') or not (0 < w <= 4096 and 0 < h <= 4096):
            raise ValueError((tag, w, h))
        if len(stream.read(w * h * 4)) != w * h * 4:
            raise EOFError('incomplete frame')
        return tag, seq


with socket.create_connection(('127.0.0.1', int(sys.argv[1])), 3) as sock, sock.makefile('rb') as stream:
    read_frame(stream)
    for i in range(5):
        sock.sendall(struct.pack('<4sIIII', b'IDNP', 2, 0, 0, 0))
        time.sleep(.3)
        start = time.monotonic()
        sock.sendall(struct.pack('<4sI4sII', b'IDNP', 0, b'IDBG', 0, 0))
        tag, seq = read_frame(stream)
        print(tag, seq, round(1000 * (time.monotonic() - start), 1), 'ms')
