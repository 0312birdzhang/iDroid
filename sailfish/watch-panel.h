// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QRectF>
#include <QString>

// Watch7,1 dimensions from fwprep/identity.go. Both Wayland and copied frames
// use the same viewport so the controls stay outside the touch digitizer.
struct WatchPanel {
    enum { Width = 352, Height = 430 };
    static QString mode() { return QStringLiteral("%1x%2").arg(int(Width)).arg(int(Height)); }

    explicit WatchPanel(QSize size) {
        const qreal fit = qMin(size.width() / (Width + 112.0), size.height() / (Height + 48.0));
        if (fit <= 0) return;
        const qreal scale = fit >= 1 ? int(fit) : fit;
        screen = QRect(QPoint(), QSize(qRound(Width * scale), qRound(Height * scale)));
        screen.moveCenter(QRect(QPoint(), size).center());
        const qreal x = screen.right() + 7 * scale;
        crown = QRectF(x, screen.top() + 75 * scale, 43 * scale, 76 * scale);
        side = QRectF(x, screen.top() + 238 * scale, 43 * scale, 100 * scale);
    }

    QRect screen;
    QRectF crown, side;
};

class WatchInput {
public:
    enum Action { Pass, Consumed, Home, PowerDown, PowerUp, Scroll };

    Action press(int id, QPointF pos, const WatchPanel& panel) {
        if (active || (!panel.crown.contains(pos) && !panel.side.contains(pos))) return Pass;
        active = true;
        contact = id;
        side = panel.side.contains(pos);
        scale = qreal(panel.screen.width()) / WatchPanel::Width;
        last = pos.y();
        turning = false;
        return side ? PowerDown : Consumed;
    }

    Action move(int id, QPointF pos, float& turn) {
        if (!active || contact != id) return Pass;
        const qreal pixels = (pos.y() - last) / scale;
        if (side || (!turning && qAbs(pixels) < 5)) return Consumed;
        turning = true;
        last = pos.y();
        turn = -pixels * 0.9;  // WatchCase.turn, in guest pixels
        return Scroll;
    }

    Action release(int id) {
        if (!active || contact != id) return Pass;
        active = false;
        return side ? PowerUp : turning ? Consumed : Home;
    }

    Action reset() {
        const bool power = active && side;
        active = false;
        return power ? PowerUp : Consumed;
    }

private:
    bool active = false, side = false, turning = false;
    int contact = 0;
    qreal last = 0, scale = 1;
};
