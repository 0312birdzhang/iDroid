// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QVector>
#include <cmath>

// ALM2 layout from guest/stopwatch/Alarm.m. UUID bytes are opaque. A signed
// minute plus one carries the enabled flag. Zero excludes an alarm from edits.
namespace Alarms {
static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN, "ALM2 requires little endian");
constexpr quint64 Magic = 0x324d4c41, Limit = 32;
enum Operation : quint64 { Read, Add, Edit, Remove, Dismiss };
struct Id {
    quint64 high = 0, low = 0;
    bool operator==(Id b) const { return high == b.high && low == b.low; }
};
struct Row {
    Id id;
    qint64 value = 0;
    double modified = 0, fired = 0, dismissed = 0;
    bool ringing() const { return fired > 0 && !dismissed; }
    bool same(const Row* b) const {
        return b && id == b->id && value == b->value && modified == b->modified &&
            fired == b->fired && dismissed == b->dismissed;
    }
};
struct Request {
    quint64 magic = Magic;
    Operation op = Read;
    double deadline = 0;
    Row before;
    qint64 desired = 0;
};
struct List {
    quint64 magic = Magic, count = 0;
    Row rows[Limit];
    const Row* find(Id key) const {
        for (quint64 i = 0; i < count; ++i) if (rows[i].id == key) return &rows[i];
        return nullptr;
    }
    bool valid() const {
        if (magic != Magic || count > Limit) return false;
        for (quint64 i = 0; i < count; ++i) {
            const Row& r = rows[i];
            if (find(r.id) != &r || r.value < -1440 || r.value > 1440 ||
                !std::isfinite(r.modified) || !std::isfinite(r.fired) || !std::isfinite(r.dismissed) ||
                r.fired < 0 || r.dismissed < 0 || (r.fired && r.value) ||
                (r.dismissed && (!r.fired || r.dismissed < r.fired))) return false;
        }
        return true;
    }
    bool same(const List& other) const {
        if (count != other.count) return false;
        for (quint64 i = 0; i < count; ++i) if (!rows[i].same(other.find(rows[i].id))) return false;
        return true;
    }
    // Return the new row, or the old row on removal. Require exactly one change.
    const Row* difference(const List& old) const {
        const Row* result = nullptr;
        for (quint64 i = 0; i < count; ++i) {
            if (rows[i].same(old.find(rows[i].id))) continue;
            if (result) return nullptr;
            result = &rows[i];
        }
        for (quint64 i = 0; i < old.count; ++i) {
            if (find(old.rows[i].id)) continue;
            if (result) return nullptr;
            result = &old.rows[i];
        }
        return result;
    }
};
static_assert(sizeof(Row) == 48 && sizeof(Request) == 80 && sizeof(List) == 1552, "ALM2");

// One session owns both sockets. Only a confirmed Add can establish identity.
// Never associate existing alarms by time. Forget all pairs on reconnect.
class Session {
    struct Link { Id ids[2]; };
    QVector<Link> links;
    List prior[2];
    bool started = false;
    Id sourceId;

    int index(int side, Id key) const {
        for (int i = 0; i < links.size(); ++i) if (links[i].ids[side] == key) return i;
        return -1;
    }
    static bool armed(const Row* a, const Row* b) {
        return a && b && a->value > 0 && a->value == b->value;
    }
    int plan(const List (&s)[2], double now, Request& q) {
        const bool phone = !s[0].same(prior[0]), watch = !s[1].same(prior[1]);
        if (!phone && !watch) return -1;
        if (phone && watch) {
            // A one-shot alarm may switch off on both sides in the same poll.
            const Row *a = s[0].difference(prior[0]), *b = s[1].difference(prior[1]);
            if (!a || !b || !a->ringing() || !b->ringing() || a->fired != b->fired ||
                index(0, a->id) < 0 || index(0, a->id) != index(1, b->id) ||
                !armed(prior[0].find(a->id), prior[1].find(b->id))) links.clear();
            return -1;
        }
        const int from = phone ? 0 : 1, to = 1 - from;
        const Row* changed = s[from].difference(prior[from]);
        if (!changed) { links.clear(); return -1; }
        sourceId = changed->id;
        const Row *old = prior[from].find(sourceId), *next = s[from].find(sourceId);
        const int link = index(from, sourceId);
        const Row* peer = link < 0 ? nullptr : s[to].find(links[link].ids[to]);
        if (old && !peer) return -1;
        if (old && next && next->ringing() && old->value > 0 &&
            (armed(old, peer) || (peer->ringing() && peer->fired == next->fired))) return -1;
        if (peer) q.before = *peer;
        // An explicit, recent Stop must follow the same observed firing on both
        // sides. A disabled switch or a missing alarm is never a Stop.
        if (old && old->ringing() && peer->ringing() && next && old->fired == peer->fired &&
            next->fired == old->fired && next->dismissed >= old->fired && next->dismissed <= now &&
            now - next->dismissed <= 2 && now - old->fired < 60) {
            links.removeAt(link);
            q.op = Dismiss;
            return to;
        }
        if (old && next && old->value && old->value == next->value && old->value == peer->value) return -1;
        if (link >= 0) links.removeAt(link);
        if (!changed->value || (old && (!old->value || old->value != peer->value))) return -1;
        if (next) {
            if (!old && s[to].count == Limit) return -1;
            for (quint64 i = 0; i < s[to].count; ++i) {
                const Row& r = s[to].rows[i];
                if (&r != peer && qAbs(r.value) == qAbs(next->value)) return -1;
            }
            q.desired = next->value;
        }
        q.op = !old ? Add : next ? Edit : Remove;
        return to;
    }
public:
    // The caller validates both lists and ends the session on any failed write.
    int target(const List (&s)[2], double now, Request& q) {
        q = Request{};
        const int to = started ? plan(s, now, q) : -1;
        prior[0] = s[0];
        prior[1] = s[1];
        started = true;
        return to;
    }
    bool confirm(int to, const Request& q, const List& reply) {
        if (!reply.valid()) return false;
        const Row* r = reply.difference(prior[to]);
        if (!r) return false;
        if (q.op == Remove) {
            if (!q.before.same(r) || reply.find(r->id)) return false;
        } else if (q.op == Dismiss) {
            if (!(r->id == q.before.id) || r->fired != q.before.fired || r->dismissed < r->fired) return false;
        } else {
            if (!reply.find(r->id) || r->value != q.desired ||
                (q.op == Add ? prior[to].find(r->id) != nullptr : !(r->id == q.before.id))) return false;
            Link link;
            link.ids[to] = r->id;
            link.ids[1 - to] = sourceId;
            links.append(link);
        }
        prior[to] = reply;
        return true;
    }
};
} // namespace Alarms
