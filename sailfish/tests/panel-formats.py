# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare two live panel clients on a changing phone screen without saving pixels."""
import socket
import struct
import sys


def exact(sock, size):
    data = bytearray(size)
    view = memoryview(data)
    while view:
        count = sock.recv_into(view)
        if not count:
            raise EOFError('panel disconnected')
        view = view[count:]
    return data


def frame(sock):
    while True:
        tag, width, height, seq = struct.unpack('<4sIII', exact(sock, 16))
        if tag in (b'IDPW', b'IDSR'):
            continue
        if tag not in (b'IDFB', b'IDBG') or not (0 < width <= 4096 and 0 < height <= 4096):
            raise ValueError((tag, width, height))
        return seq, tag, width, height, exact(sock, width * height * 4)


address = ('127.0.0.1', int(sys.argv[1]))
with socket.create_connection(address, 6) as old, socket.create_connection(address, 6) as new:
    new.sendall(struct.pack('<4sI4sII', b'IDNP', 0, b'IDBG', 0, 0))
    left, right = frame(old), frame(new)
    for attempt in range(30):
        # The first picture can precede negotiation. A busy compositor can also
        # change the front buffer between a sequence notification and a scan.
        if left[0] == right[0] and right[1] == b'IDBG':
            a, b = left[4], right[4]
            if (left[1] == b'IDFB' and left[2:4] == right[2:4]
                    and a[0::4] == b[2::4] and a[1::4] == b[1::4] and a[2::4] == b[0::4]
                    and a[3::4] == b[3::4] == bytes([255]) * (len(a) // 4)):
                print('Matched RGBA and BGRA at sequence', left[0], left[2:4])
                break
        if left[0] < right[0]:
            left = frame(old)
        else:
            right = frame(new)
    else:
        raise RuntimeError('No matching RGBA/BGRA pair')
