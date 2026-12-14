// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>

// One inbound stream. See the panel's IapSdp and IncomingRfcomm and Bluetooth
// Core Vol 3 A/B. The host never interprets the accessory's iAP payload.
class IapMux {
public:
    void start();
    void receive(const QByteArray& l2cap);
    void data(const QByteArray& bytes);
    bool ready() const { return state == Open; }
    bool closed() const { return state == Closed; }
    int phase() const { return static_cast<int>(state); }
    QByteArray events, output;
private:
    enum State { Connecting, Configuring, Query, Mux, Parameters, Channel, Open, Closed } state = Connecting;
    int local = 69, remote = 0, dlci = 0, mtu = 127, credits = 0, granted = 0;
    bool configured = false, acknowledged = false, creditMode = false, paused = false, modemPaused = false;
    QByteArray pending;
    void send(int cid, const QByteArray& body);
    void signal(int code, int id, const QByteArray& args);
    void command(int code, int id, const QByteArray& args);
    void frame(int addr, int ctrl, const QByteArray& body = {});
    void rfcomm(const QByteArray& packet);
    void flush();
};
