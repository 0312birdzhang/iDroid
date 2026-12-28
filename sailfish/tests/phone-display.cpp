// SPDX-License-Identifier: GPL-3.0-or-later
#include "../phone-display.h"
#include <cassert>

int main() {
    assert(PhoneDisplay::refresh(0, 119.88) == 120);
    assert(PhoneDisplay::refresh(60, 90) == 60);
    assert(PhoneDisplay::refresh(30, 59.94) == 30);
    assert(PhoneDisplay::refresh(0, 0) == 60);
    const QSize jolla(1032, 2272);
    assert(PhoneDisplay::fit(jolla, -1, true, false).spec() == "780x1688@2");
    assert(PhoneDisplay::fit(jolla, 0, true, false).spec() == "780x1716@2");
    assert(PhoneDisplay::fit(jolla.transposed(), 0, false, false).spec() == "960x2112@3");
    assert(PhoneDisplay::fit(jolla, 0, true, false).cameraHole({310,0,414,66}).isEmpty());
    const auto d = PhoneDisplay::fit({1080,2340}, 0, false, false);
    assert(d.spec() == "1080x2340@3");
    assert(d.cameraHole({519,39,42,42}) == "20.00,14.00,14.00");
    assert(d.cameraHole({100,39,42,42}).isEmpty());
    assert(PhoneDisplay::fit({1080,2800}, 390, false, false).rows == 844);
    assert(PhoneDisplay::fit({1080,2800}, 390, false, true).rows == 976);
    for (int width : {320,346,360,390,406,460,520}) {
        for (int height : {0,1200,2160,2272,2500,3000}) {
            auto x = PhoneDisplay::fit({1032,height}, width, false, true);
            assert(x.points == width && x.rows % 2 == 0 && x.rows * 3 <= 4096);
            assert(x.rows >= 2 * ((width * 422 + 195) / 390));
            assert(x.rows <= 2 * ((width * 5 + 2) / 4));
        }
    }
}
