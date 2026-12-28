// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQuickView>
#include <QTimer>
#include <QVariantList>
#include <QWindow>

#include "ipa-installer.h"

// Independent implementation of the notification-layer/input-region design in
// RooTheater-SailfishOS commit 1e1afa71128b880aa3658ff5a0cd593f2fd0ca1c.
class HomeOverlay : public QObject {
    Q_OBJECT
public:
    explicit HomeOverlay(QWindow* panel);
    ~HomeOverlay() override;
    void setExternalActive(bool active);
    void setEnabled(bool enabled);
    Q_INVOKABLE void setButtonRects(const QVariantList& rects);
    Q_INVOKABLE void savePosition(qreal x, qreal y);
    Q_INVOKABLE void goHome();
    Q_INVOKABLE bool guestAction(const QString& command);
    Q_INVOKABLE void refreshNetwork();
    Q_INVOKABLE void refreshOutputs();
    Q_INVOKABLE void preferOutput(const QString& name);
    Q_INVOKABLE bool relaunch(bool restart);
    Q_INVOKABLE bool startWatch();
    void setWatchAvailable(bool available);
    void setConnected(bool connected);
    Q_INVOKABLE void openIpaPicker();
    Q_INVOKABLE void closeIpaPicker();
    void setIpaRoot(const QString& root);
    void setPlaying(bool playing);

signals:
    void mediaKey(int usage);
    void homeRequested();
    void swipeRequested(const QString& action);
    void networkChanged(const QString& description);
    void outputsChanged(const QVariantList& outputs);
    void outputFailed();
    void externalChanged(bool active);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void updateVisibility();
    void applyRegions();
    void ensureIpaPicker();
    QWindow* panel;
    IpaInstaller ipaInstaller;
    QQuickView view;
    QString ipaRoot;
    QQuickView* ipaPickerView = nullptr;
    QTimer pickerActivation;
    bool ipaPickerOpen = false;
    bool externalActive = false;
    bool enabled = false;
};
