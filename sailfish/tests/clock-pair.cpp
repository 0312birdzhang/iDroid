// SPDX-License-Identifier: GPL-3.0-or-later
#include "../clock-pair.h"
#include <cassert>

using namespace ClockPair;
int main() {
    Pair<Stopwatch> stop;
    Stopwatch samples[2];
    samples[0].epoch = 1;
    samples[1].epoch = 2;
    samples[0].state = samples[1].state = 0;
    assert(stop.target(samples, 1000) == -1);
    samples[0].state = 2;
    samples[0].value = 1000;
    assert(stop.target(samples, 1000) == 1);
    auto change = samples[1].request(samples[0], 1000);
    assert(change.expected == 0 && change.state == 2 && change.epoch == 2 && change.deadline == 1000.75);
    assert(stop.confirm(samples, 1, change, 1000));
    samples[1].count = 1;
    samples[1].laps[0] = 3.5;
    assert(stop.target(samples, 1004) == 0);
    change = samples[0].request(samples[1], 1004);
    assert(change.previousCount == 0 && change.count == 1);
    assert(stop.confirm(samples, 0, change, 1004));
    samples[0].value++;
    samples[1].value--;
    assert(stop.target(samples, 1005) == -1);
    samples[1].value = samples[0].value;
    assert(stop.target(samples, 1005) == -1);
    samples[0].epoch++;
    samples[0].state = 1;
    assert(stop.target(samples, 1006) == -1);
    samples[0].count = 129;
    assert(!samples[0].valid(1006));

    Pair<Countdown> timer;
    Countdown c[2];
    Countdown run;
    run.high = 1;
    run.state = 3;
    run.value = 1060;
    run.duration = 60;
    c[0] = run;
    assert(timer.target(c, 1000) == -1); // pre-existing countdown
    c[0] = Countdown{};
    assert(timer.target(c, 1000) == -1);
    c[0] = run;
    assert(timer.target(c, 1000) == 1);
    auto start = c[1].request(run, 1000);
    assert(start.change == 3 && start.desired == 1060 && start.seconds == 60);
    auto reply = run;
    reply.high = 2;
    assert(timer.confirm(c, 1, reply, 1000));
    c[1].state = 2;
    c[1].value = 55;
    assert(timer.target(c, 1005) == 0);
    auto pause = c[0].request(c[1], 1005);
    assert(pause.change == 2 && pause.high == 1 && pause.desired == 55);
    reply = c[1];
    reply.high = 1;
    assert(timer.confirm(c, 0, reply, 1005));
    c[0] = Countdown{};
    assert(timer.target(c, 1006) == 1);
    assert(c[1].request(c[0], 1006).change == 1);
    assert(!timer.confirm(c, 1, reply, 1006));
    assert(timer.target(c, 1007) == -1);
    c[1] = Countdown{};
    assert(timer.target(c, 1007) == -1);
    c[0] = c[1] = run;
    assert(timer.target(c, 1007) == -1);
    c[1] = Countdown{};
    assert(timer.target(c, 1008) == -1); // simultaneous starts must not arm a pair
    assert(!run.valid(1060));
}
