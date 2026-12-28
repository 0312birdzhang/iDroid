// SPDX-License-Identifier: GPL-3.0-or-later
#include "../location-report.h"
#include <cassert>

int main() {
    using namespace LocationReport;
    assert(!demand(false, 2) && !demand(true, 0) && demand(true, 1) == 1 && demand(true, 2) == 2);
    Filter filter;
    Fix f{1, -2, 3, 4, 5, 6, 360, 20000};
    auto report = [&] { return filter.encode(f, 21000, 11000000000LL); };
    const auto packet = report();
    assert(packet.size() == 48);
    assert(packet.left(40).toHex() == "49444c43000000000000f03f00000000000000c000004040000080400000a0400000c040000080bf");
    assert(qFromLittleEndian<qint64>(reinterpret_cast<const uchar*>(packet.constData()) + 40) == 10000000000LL);
    assert(report().isEmpty());
    f.horizontal = 80;
    f.whenMs = 23000;
    assert(report().isEmpty());
    f.whenMs = 23001;
    assert(report().size() == 48);
    f.whenMs = 27000;
    assert(report().isEmpty());
    filter = Filter{};
    f.whenMs = 10000;
    assert(report().isEmpty());
    f.whenMs = 20000;
    f.horizontal = -1;
    assert(report().isEmpty());
}
