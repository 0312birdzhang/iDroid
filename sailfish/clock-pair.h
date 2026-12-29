// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QtGlobal>
#include <cmath>

// The two little-endian native messages in guest/stopwatch/{Stopwatch,Countdown}.m.
// Both guests share the host's wall clock. Absolute times use the 2001 epoch.
namespace ClockPair {
static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN, "Native clock records require little endian");
struct Stopwatch {
    quint64 magic = 0x324e5453, epoch = 0, expected = 0, state = 3;
    double value = 0, before = 0, deadline = 0;
    quint64 previousCount = 0, count = 0;
    double laps[128]{};
    bool canStart() const { return true; }
    bool valid(double) const {
        if (magic != 0x324e5453 || !epoch || state > 2 || count > 128 ||
            !std::isfinite(value) || value < 0 || (!state && (value || count))) return false;
        for (quint64 i = 0; i < count; ++i) if (laps[i] < 0 || !std::isfinite(laps[i])) return false;
        return true;
    }
    bool same(const Stopwatch& other) const {
        if (state != other.state || std::abs(value - other.value) > .001 || count != other.count) return false;
        for (quint64 i = 0; i < count; ++i) if (std::abs(laps[i] - other.laps[i]) > .001) return false;
        return true;
    }
    bool follows(const Stopwatch& other) const { return epoch == other.epoch; }
    bool canCopy(const Stopwatch&) const { return true; }
    Stopwatch request(const Stopwatch& next, double now) const {
        Stopwatch out = next;
        out.epoch = epoch;
        out.expected = state;
        out.before = value;
        out.previousCount = count;
        out.deadline = now + .75;
        return out;
    }
};
static_assert(sizeof(Stopwatch) == 1096, "STN2");

struct Countdown {
    quint64 magic = 0x31524454, state = 0, high = 0, low = 0;
    double value = 0, duration = 0;
    quint64 change = 0;
    double desired = 0, seconds = 0, deadline = 0;
    bool canStart() const { return !state; }
    bool valid(double now) const {
        if (magic != 0x31524454) return false;
        if (!state) return value == 0 && duration == 0;
        const double left = state == 3 ? value - now : value;
        return (state == 2 || state == 3) && (high || low) && duration >= 1 && duration <= 86400 &&
            left >= 1 && left <= duration + .1;
    }
    bool same(const Countdown& other) const {
        return state == other.state && duration == other.duration && std::abs(value - other.value) < .25;
    }
    bool follows(const Countdown& other) const {
        return !state || !other.state || (high == other.high && low == other.low && duration == other.duration);
    }
    bool canCopy(const Countdown& prior) const {
        return prior.state ? state != prior.state : state == 3;
    }
    Countdown request(const Countdown& next, double now) const {
        Countdown out = *this;
        out.change = next.state ? next.state : 1;
        out.desired = next.value;
        out.seconds = next.duration;
        out.deadline = now + 1;
        return out;
    }
};
static_assert(sizeof(Countdown) == 80, "TDR1");

// Authority to change one side starts with agreement. For countdowns this must be
// an idle pair. A restart, conflict or unconfirmed write discards the agreement.
template<class T> class Pair {
    T prior[2];
    bool agreed = false;
public:
    int target(const T (&sample)[2], double now) {
        bool live = agreed;
        agreed = false;
        for (int i = 0; i < 2; ++i) {
            if (!sample[i].valid(now)) return -1;
            if (live && (!prior[i].valid(now) || !sample[i].follows(prior[i]))) live = false;
        }
        if (sample[0].same(sample[1])) {
            if (sample[0].canStart() || (live && !prior[0].canStart())) remember(sample);
            return -1;
        }
        if (!live) return -1;
        const bool a = sample[0].same(prior[0]), b = sample[1].same(prior[1]);
        if (a == b) return -1;
        const int source = a ? 1 : 0;
        return sample[source].canCopy(prior[source]) ? 1 - source : -1;
    }
    bool confirm(T (&sample)[2], int target, const T& reply, double now) {
        if (!reply.valid(now) || !reply.same(sample[1 - target]) || !reply.follows(sample[target])) return false;
        sample[target] = reply;
        remember(sample);
        return true;
    }
private:
    void remember(const T (&sample)[2]) {
        prior[0] = sample[0];
        prior[1] = sample[1];
        agreed = true;
    }
};
} // namespace ClockPair
