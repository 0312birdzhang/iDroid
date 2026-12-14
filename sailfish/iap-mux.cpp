// SPDX-License-Identifier: GPL-3.0-or-later
#include "iap-mux.h"
#include <QtEndian>

namespace {
QByteArray le(int n) { return QByteArray(1, char(n)) + char(n >> 8); }
int word(const QByteArray& p, int i) { return qFromLittleEndian<quint16>((const uchar*)p.constData() + i); }
char fcs(const QByteArray& p, int count) {
    int crc = 255;
    for (int i = 0; i < count; ++i) {
        crc ^= uchar(p[i]);
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xe0 : 0);
    }
    return char(255 - crc);
}
}

void IapMux::send(int cid, const QByteArray& body) {
    if (body.size() > 247 || events.size() > 65536) { state = Closed; return; }
    events += QByteArray::fromHex("020120") + le(body.size()+4) + le(body.size()) + le(cid) + body;
}

void IapMux::signal(int code, int id, const QByteArray& args) {
    send(1, QByteArray(1, char(code)) + char(id) + le(args.size()) + args);
}

void IapMux::start() { signal(2, 75, le(1) + le(local)); }

void IapMux::receive(const QByteArray& p) {
    if (closed() || p.size() < 5 || word(p, 0) != p.size()-4) return;
    const int cid = word(p, 2);
    if (cid == 1) {
        for (int i = 4; !closed() && i+4 <= p.size();) {
            int n = word(p, i+2);
            if (i+4+n > p.size()) return;
            command(uchar(p[i]), uchar(p[i+1]), p.mid(i+4, n));
            i += 4+n;
        }
    } else if (cid == local && state == Query) {
        // One complete SDP ServiceSearchAttributeResponse for transaction 1.
        int pos = p.indexOf(QByteArray::fromHex("350519000308"), 11);
        if (p.size() < 12 || p.mid(4,3) != QByteArray::fromHex("070001") || !p.endsWith('\0') ||
            (uchar(p[7])*256 + uchar(p[8])) != p.size()-9 ||
            (uchar(p[9])*256 + uchar(p[10])) != p.size()-12 || pos < 0 || pos+7 >= p.size() ||
            uchar(p[pos+6]) < 1 || uchar(p[pos+6]) > 30) { state = Closed; return; }
        dlci = 2 * uchar(p[pos+6]);
        signal(6, 77, le(remote) + le(local));
        local = 68;
        remote = 0;
        configured = acknowledged = false;
        state = Connecting;
        signal(2, 65, le(3) + le(local));
    } else if (cid == 68 && local == 68 && state >= Mux && p.size() <= 251) {
        rfcomm(p.mid(4));
    }
}

void IapMux::command(int code, int id, const QByteArray& a) {
    if (!id || a.size() < 2) return;
    const int connectId = local == 69 ? 75 : 65;
    int dest = word(a, 0);
    if (code == 1 && (id == connectId || id == connectId+1)) { state = Closed; return; }
    if (a.size() < 4) return;
    if (code == 3 && id == connectId && state == Connecting && a.size() == 8 && word(a,2) == local) {
        if (word(a,4) == 1) return;
        if (word(a,4) || dest < 64) { state = Closed; return; }
        remote = dest;
        state = Configuring;
        signal(4, id+1, le(remote) + le(0) + le(0x0201) + le(local == 69 ? 1008 : 247));
    } else if (dest == local && remote) {
        if (code == 6 && word(a,2) == remote) {
            signal(7, id, a.left(4));
            state = Closed;
        } else if (code == 4) {
            if (word(a,2)) { state = Closed; return; }
            for (int i = 4; i < a.size();) {
                if (i+2 > a.size()) { state = Closed; return; }
                int type = uchar(a[i]), size = uchar(a[i+1]);
                i += 2;
                if (i+size > a.size() || ((type & 127) == 1 && (size != 2 || word(a,i) < 48)) ||
                    (type == 4 && (size != 9 || a[i])) ||
                    (type < 128 && type != 1 && type != 2 && type != 4 && type != 5)) {
                    signal(5, id, le(remote)+le(0)+le(2));
                    state = Closed;
                    return;
                }
                if (local == 68 && (type & 127) == 1) mtu = qMin(mtu, word(a,i)-5);
                i += size;
            }
            configured = true;
            signal(5, id, le(remote)+le(0)+le(0));
        } else if (code == 5 && id == connectId+1 && a.size() >= 6) {
            if (word(a,4) == 4) return;
            if (word(a,2) || word(a,4)) { state = Closed; return; }
            acknowledged = true;
        }
    }
    if (state != Configuring || !configured || !acknowledged) return;
    if (local == 69) {
        state = Query;
        send(remote, QByteArray::fromHex("060001001b35111c00000000decafadedecadeafdecacafe03c0350309000400"));
    } else {
        state = Mux;
        frame(3, 63);
    }
}

void IapMux::frame(int addr, int ctrl, const QByteArray& body) {
    QByteArray p = QByteArray(1, char(addr)) + char(ctrl) + char(2*body.size()+1) + body;
    p += fcs(p, ctrl == 239 ? 2 : 3);
    send(remote, p);
}

void IapMux::rfcomm(const QByteArray& p) {
    if (p.size() < 4 || !(p[0]&1) || !(p[2]&1)) return;
    const int d = uchar(p[0]) >> 2, ctrl = uchar(p[1]), size = uchar(p[2]) >> 1;
    const int addr = (dlci << 2) | 3;
    bool grant = ctrl == 255 && d == dlci && creditMode;
    if ((d && d != dlci) || p.size() != size+4+grant ||
        p.at(p.size()-1) != fcs(p, ctrl == 239 || grant ? 2 : 3)) return;
    if (ctrl == 115 && !size && (p[0]&2)) {
        if (state == Mux && !d) {
            state = Parameters;
            frame(3, 239, QByteArray::fromHex("8311") + char(dlci) + QByteArray::fromHex("f00700") +
                  le(mtu) + QByteArray::fromHex("0007"));
        } else if (state == Channel && d == dlci) {
            state = Open;
            frame(3, 239, QByteArray::fromHex("e305") + char(addr) + char(141));
            flush();
        }
    } else if (ctrl == 83 || ctrl == 31 || ctrl == 15) {
        if (ctrl == 83) frame((d << 2) | 1, 115);
        signal(6, 67, le(remote)+le(local));
        state = Closed;
    } else if (ctrl == 239 && !d && size >= 2 && uchar(p[4]) == 2*size-3) {
        int type = uchar(p[3]);
        if (type == 129 && state == Parameters && size == 10 && p[5] == dlci) {
            if (!word(p,9) || (p[6] && uchar(p[6]) != 224)) { state = Closed; return; }
            mtu = qMin(mtu, word(p,9));
            creditMode = p[6] != 0;
            credits = p[12] & 7;
            granted = creditMode ? 7 : 0;
            state = Channel;
            frame(addr, 63);
        } else if (type & 2) {
            QByteArray reply = p.mid(3, size);
            reply[0] = char(type & ~2);
            if (type == 227 && size >= 4 && (uchar(p[5]) >> 2) == dlci)
                modemPaused = !creditMode && (p[6]&2);
            else if (type == 99 || type == 163) paused = type == 99;
            else if (type != 35) reply = QByteArray::fromHex("1103") + char(type);
            frame(3, 239, reply);
            flush();
        }
    } else if (ready() && d == dlci && (ctrl == 239 || grant)) {
        if (size > mtu || (creditMode && size && !granted)) { state = Closed; return; }
        if (grant) credits = qMin(65535, credits + uchar(p[3]));
        if (size) {
            output += p.mid(3+grant, size);
            if (creditMode && --granted <= 2) {
                QByteArray add = QByteArray(1, char(addr)) + QByteArray::fromHex("ff0105");
                add += fcs(add, 2);
                granted += 5;
                send(remote, add);
            }
        }
        flush();
    }
}

void IapMux::data(const QByteArray& bytes) {
    if (bytes.size() > 32768-pending.size()) { state = Closed; return; }
    pending += bytes;
    flush();
}

void IapMux::flush() {
    while (ready() && !paused && !modemPaused && !pending.isEmpty() && (!creditMode || credits)) {
        if (creditMode) --credits;
        frame((dlci << 2) | 3, 239, pending.left(mtu));
        pending.remove(0, mtu);
    }
}
