// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQuickView>
#include <QWindow>

// Independent implementation of the notification-layer/input-region design in
// RooTheater-SailfishOS commit 1e1afa71128b880aa3658ff5a0cd593f2fd0ca1c.
class HomeOverlay : public QObject {
    Q_OBJECT
public:
    explicit HomeOverlay(QWindow* panel);
    void setEnabled(bool enabled);
    Q_INVOKABLE void setButtonRect(qreal homeX, qreal y, qreal size);
    Q_INVOKABLE void savePosition(qreal x, qreal y);
    Q_INVOKABLE void goHome();

signals:
    void homeRequested();

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void updateVisibility();
    void applyRegions();
    QWindow* panel;
    QQuickView view;
    bool enabled = false;
};
