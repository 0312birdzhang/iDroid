// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QRect>

#include <memory>

class QWindow;

class DirectDisplay : public QObject {
    Q_OBJECT
public:
    explicit DirectDisplay(QWindow* window);
    ~DirectDisplay() override;

    // Start the receiver before passing its socket name to gpu-host's relay.
    QByteArray listen();
    void stop();
    void update(bool visible, const QRect& area);
    void surfaceDestroyed();
    void copiedFrame();

    bool active() const;
    QRect pictureRect() const;

signals:
    void activeChanged();
    void frameDone();
    void linkLost();

private:
    struct State;
    std::unique_ptr<State> state;
};
