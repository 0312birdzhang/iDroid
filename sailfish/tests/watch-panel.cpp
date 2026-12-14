// SPDX-License-Identifier: GPL-3.0-or-later
#include "../watch-panel.h"
#include <cassert>

int main() {
    assert(WatchPanel::mode() == "352x430");
    for (QSize size : {QSize(1080, 2400), QSize(2400, 1080), QSize(720, 1600), QSize(360, 420)}) {
        WatchPanel panel(size);
        QRectF bounds(QPointF(), size);
        assert(bounds.contains(panel.screen) && bounds.contains(panel.crown) && bounds.contains(panel.side));
        assert(!panel.crown.intersects(panel.screen) && !panel.side.intersects(panel.screen));
        assert(!panel.crown.intersects(panel.side));
        assert(qAbs(panel.screen.height() * 352 - panel.screen.width() * 430) < 430);
        const auto crown = panel.crown.center();
        WatchInput input;
        float turn = 0;
        assert(input.press(0, panel.screen.center(), panel) == WatchInput::Pass);
        assert(input.press(1, crown, panel) == WatchInput::Consumed);
        assert(input.move(1, crown + QPointF(0, 1), turn) == WatchInput::Consumed);
        assert(input.release(0) == WatchInput::Pass);
        assert(input.release(1) == WatchInput::Home);
        assert(input.press(2, crown, panel) == WatchInput::Consumed);
        const qreal scale = panel.screen.width() / 352.0;
        assert(input.move(2, crown + QPointF(0, 100 * scale), turn) == WatchInput::Scroll && turn == -90);
        assert(input.move(2, crown, turn) == WatchInput::Scroll && turn == 90);
        assert(input.release(2) == WatchInput::Consumed);
        assert(input.press(3, panel.side.center(), panel) == WatchInput::PowerDown);
        assert(input.reset() == WatchInput::PowerUp);
        assert(input.release(3) == WatchInput::Pass);
        assert(input.press(4, panel.side.center(), panel) == WatchInput::PowerDown);
        assert(input.release(4) == WatchInput::PowerUp);
    }
}
