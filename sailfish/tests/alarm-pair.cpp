// SPDX-License-Identifier: GPL-3.0-or-later
#include "../alarm-pair.h"
#include <cassert>
#include <limits>
#include <utility>

using namespace Alarms;
namespace {
Row alarm(quint64 id, qint64 value, double fired = 0, double stopped = 0) {
    Row r;
    r.id.high = id;
    r.id.low = 42;
    r.value = value;
    r.modified = 100;
    r.fired = fired;
    r.dismissed = stopped;
    return r;
}
struct Fixture {
    Session session;
    List s[2];
    Request q;
    int poll(double now = 120) {
        assert(s[0].valid() && s[1].valid());
        return session.target(s, now, q);
    }
    Fixture() {
        assert(poll() < 0);
        s[0].rows[0] = alarm(11, 401);
        s[0].count = 1;
        assert(poll() == 1 && q.op == Add && q.desired == 401);
        s[1].rows[0] = alarm(12, 401);
        s[1].count = 1;
        assert(session.confirm(1, q, s[1]) && poll() < 0);
    }
};
}

int main() {
    List list;
    list.count = Limit + 1;
    assert(!list.valid());
    list.count = 2;
    list.rows[0] = list.rows[1] = alarm(1, 1440);
    assert(!list.valid());
    list.rows[1] = alarm(2, -1440);
    auto reordered = list;
    std::swap(reordered.rows[0], reordered.rows[1]);
    assert(list.valid() && list.same(reordered));
    for (Row bad : {alarm(2, -1441), alarm(2, 1441), alarm(2, 12, 101), alarm(2, 0, 0, 99),
                    alarm(2, 0, 100, 99), alarm(2, 0, std::numeric_limits<double>::infinity())}) {
        list.rows[1] = bad;
        assert(!list.valid());
    }
    Fixture f;
    f.s[1].rows[0].value = -1;
    assert(f.poll() == 0 && f.q.op == Edit && f.q.before.id.high == 11 && f.q.desired == -1);
    f.s[0].rows[0].value = -1;
    assert(f.session.confirm(0, f.q, f.s[0]));
    f.s[0].count = 0;
    assert(f.poll() == 1 && f.q.op == Remove && f.q.before.id.high == 12);
    assert(!f.session.confirm(1, f.q, f.s[1]));
    f.s[1].count = 0;
    assert(f.session.confirm(1, f.q, f.s[1]));

    Fixture conflict;
    conflict.s[0].rows[0].value = conflict.s[1].rows[0].value = 402;
    assert(conflict.poll() < 0);
    conflict.s[0].count = 0;
    assert(conflict.poll() < 0);
    conflict.s[0].rows[0] = alarm(22, -402);
    conflict.s[0].count = 1;
    assert(conflict.poll() < 0); // same minute, opposite enabled flag
    conflict.s[0].rows[0].value = 123;
    assert(conflict.poll() < 0);
    conflict.s[1].rows[1] = alarm(13, 55);
    conflict.s[1].count = 2;
    assert(conflict.poll() == 0 && conflict.q.op == Add);
    conflict.s[0].rows[1] = alarm(14, 55);
    conflict.s[0].count = 2;
    ++conflict.s[0].rows[0].modified;
    assert(!conflict.session.confirm(0, conflict.q, conflict.s[0]));

    for (bool staggered : {true, false}) {
        Fixture stop;
        stop.s[0].rows[0] = alarm(11, 0, 115);
        if (staggered) assert(stop.poll() < 0);
        stop.s[1].rows[0] = alarm(12, 0, 115);
        assert(stop.poll() < 0);
        auto stale = stop;
        stale.s[0].rows[0].dismissed = 116;
        assert(stale.poll() < 0);
        auto disabled = stop;
        disabled.s[0].rows[0] = alarm(11, -401);
        assert(disabled.poll() < 0);
        auto old = stop;
        old.s[0].rows[0].dismissed = 180;
        assert(old.poll(180) < 0);
        stop.s[1].rows[0].dismissed = 119;
        assert(stop.poll() == 0 && stop.q.op == Dismiss && stop.q.before.fired == 115);
        stop.s[0].rows[0].dismissed = 120;
        assert(stop.session.confirm(0, stop.q, stop.s[0]));
    }
    Fixture mismatch;
    mismatch.s[0].rows[0] = alarm(11, 0, 115);
    mismatch.s[1].rows[0] = alarm(12, 0, 116);
    assert(mismatch.poll() < 0);
    mismatch.s[1].rows[0].dismissed = 119;
    assert(mismatch.poll() < 0);
}
