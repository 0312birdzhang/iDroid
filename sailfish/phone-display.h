// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QRect>
#include <QString>
#include <QtMath>

// The interface widths and even-point rounding are shared with PhoneDisplay.java
// and kernel/identity.cpp. A zero width selects Auto, -1 the fixed iPhone 14.
struct PhoneDisplay {
    int points = 390, rows = 844, scale = 3;
    QSize panel;

    static int refresh(int limit, double reported) {
        const int hz = reported >= 10 && reported <= 240 ? qRound(reported) : 60;
        return limit == 30 || limit == 60 ? qMin(hz, limit) : hz;
    }

    static PhoneDisplay fit(QSize size, int requested, bool reduced, bool immersive) {
        PhoneDisplay d;
        d.scale = reduced ? 2 : 3;
        if (size.width() > size.height()) size.transpose();
        d.panel = size;
        if (requested == -1) return d;
        const double stock = 844.0 / 390;
        double ratio = size.width() > 0 ? double(size.height()) / size.width() : 0;
        const bool autoWidth = !requested && ratio >= stock && ratio <= (immersive ? 2.5 : 21.0 / 9);
        if (autoWidth) d.points = 320;
        for (int w : {320, 346, 360, 390, 406, 460, 520}) {
            if (requested == w || (autoWidth && w <= 390 && w * d.scale <= size.width())) d.points = w;
        }
        if (immersive && ratio > 21.0 / 9) ratio = qMin(2.5, ratio);
        else if (ratio < stock || ratio > 21.0 / 9) ratio = stock;
        d.rows = 2 * qRound(d.points * ratio / 2);
        return d;
    }

    QString mode() const { return QStringLiteral("%1x%2").arg(points * scale).arg(rows * scale); }
    QString spec() const { return mode() + QLatin1Char('@') + QString::number(scale); }

    // Silica reports [x,y,width,height]. Match the upstream constraints for a
    // central camera. A wide notch, pillarboxing or a side cutout keeps stock UI.
    QByteArray cameraHole(QRect hole) const {
        if (panel.isEmpty() || hole.isEmpty() || panel.width() >= panel.height()) return {};
        const double pt = qMin(double(panel.width()) / points, double(panel.height()) / rows);
        if (panel.height() - rows * pt > 2 * pt || panel.width() - points * pt > 2 * pt) return {};
        const int bottom = hole.y() + hole.height();
        const int top = hole.y() > 0 ? hole.y() : bottom - hole.width();
        const double centre = (bottom + top) / (2 * pt), height = (bottom - top) / pt;
        if (top <= 0 || hole.width() > panel.width() * .3 || bottom > panel.height() * .08 ||
            height > 36.67 || qMax(28.0, height + 4) > 2 * (centre - 2) ||
            qAbs(hole.x() + hole.width() * .5 - panel.width() * .5) > 2 * pt) return {};
        return QByteArray::number(centre, 'f', 2) + ',' + QByteArray::number(hole.width() / pt, 'f', 2)
            + ',' + QByteArray::number(height, 'f', 2);
    }
};
