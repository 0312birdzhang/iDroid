// SPDX-License-Identifier: GPL-3.0-or-later
#include "../cellular-report.h"
#include <cassert>

int main() {
    auto r = CellularReport::empty();
    assert(r.size() == 132 && r.left(4) == "IDCL");
    const QString name = QString(59, 'x') + QChar(0x4e2d);
    CellularReport::set(r, 1, {{"Status","roaming"},{"Strength",quint8(87)},{"Technology","lte"},{"Name",name}});
    assert(r.at(68) == 5 && r.at(69) == 4 && r.at(70) == 6 && r.at(130) == 0 && r.at(131) == 0);
    CellularReport::set(r, 0, {{"Status","registered"},{"Strength",50},{"Technology","nr"}});
    assert(r.at(4) == 5 && r.at(5) == 2 && r.at(6) == 10 && r.at(68) == 5);
    CellularReport::set(r, 1, {{"Status","denied"}});
    assert(r.at(68) == 2 && r.mid(69) == QByteArray(63, 0));
    CellularReport::set(r, 0, {});
    assert(r.mid(4,64) == QByteArray(64, 0));
}
