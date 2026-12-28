// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QtGlobal>

// A side button toggles power. Only a new IDPW report confirms that the
// previous press landed. In particular, returning while the lock is still
// pending must not mistake the previous lit report for a successful wake.
class GuestLock {
public:
    void want(bool awake, qint64 now) {
        target = awake;
        expires = now + 30000;
    }
    bool pending() const { return target >= 0; }
    bool step(bool known, bool lit, bool fresh, qint64 now) {
        if (now >= expires) target = inFlight = -1;
        if (!pending() || !known) return false;
        if (fresh && inFlight == int(lit)) inFlight = -1;
        if (inFlight >= 0 && now < retryAt) return false;
        if (target == int(lit)) {
            if (inFlight < 0 || fresh) target = inFlight = -1;
            return false;
        }
        inFlight = target;
        retryAt = now + 3000;
        return true;
    }
private:
    int target = -1, inFlight = -1;
    qint64 expires = 0, retryAt = 0;
};
