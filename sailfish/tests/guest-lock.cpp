// SPDX-License-Identifier: GPL-3.0-or-later
#include "../guest-lock.h"
#include <cassert>

int main() {
    GuestLock lock;
    assert(!lock.step(true, true, true, 1));
    lock.want(false, 5);
    assert(!lock.step(false, true, false, 10));
    assert(lock.step(true, true, true, 20));
    assert(!lock.step(true, true, true, 50));
    lock.want(true, 60);
    assert(!lock.step(true, true, false, 60) && lock.pending());
    assert(lock.step(true, false, true, 400));
    assert(!lock.step(true, true, true, 600) && !lock.pending());
    lock.want(false, 1000);
    assert(lock.step(true, true, false, 1000));
    assert(!lock.step(true, true, false, 3999));
    assert(lock.step(true, true, false, 4000));
    assert(!lock.step(true, true, false, 31000) && !lock.pending());
}
