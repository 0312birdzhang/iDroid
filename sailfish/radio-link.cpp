// SPDX-License-Identifier: GPL-3.0-or-later
#include "radio-link.h"
#include <algorithm>
#include <fcntl.h>
#include <poll.h>
#include <QtEndian>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
const QString path = "/dev/idroid/panel/iap";
const QString uuid = "00000000-deca-fade-deca-deafdecacafe";
QDBusMessage call(const QString& object, const QString& interface, const QString& method,
                  const QVariantList& args = {}) {
    auto request = QDBusMessage::createMethodCall("org.bluez", object, interface, method);
    request.setArguments(args);
    return QDBusConnection::systemBus().call(request, QDBus::Block, 1500);
}
QVariantMap properties(const QString& object, const QString& iface) {
    QDBusReply<QVariantMap> reply = call(object, "org.freedesktop.DBus.Properties", "GetAll", {iface});
    return reply.value();
}
QByteArray address(const QVariantMap& props) {
    auto mac = props.value("Address").toString().toUpper();
    if (!QRegExp("([0-9A-F]{2}:){5}[0-9A-F]{2}").exactMatch(mac)) return {};
    mac.remove(':');
    return mac == "000000000000" || mac == "FFFFFFFFFFFF" ? QByteArray() : mac.toLatin1();
}
QByteArray hex(const char* value) { return QByteArray::fromHex(value); }
}

bool RadioLink::start(QProcessEnvironment& env) {
    stop();
    // BlueZ can expose hci1 while hci0 belongs to another stack.
    for (const auto& entry : QDir("/sys/class/bluetooth").entryList({"hci[0-9]*"}, QDir::Dirs)) {
        if (!QRegExp("hci[0-9]+").exactMatch(entry)) continue;
        QString object = "/org/bluez/" + entry;
        auto mac = address(properties(object, "org.bluez.Adapter1"));
        if (mac.isEmpty()) continue;
        adapter = object;
        env.insert("IDROID_PAIRED_PHONE", QString::fromLatin1(mac));
        break;
    }
    if (adapter.isEmpty()) return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    int n = snprintf(addr.sun_path+1, sizeof(addr.sun_path)-1, "dev.idroid.panel.radio.%u", getuid());
    server = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (server < 0 || bind(server, reinterpret_cast<sockaddr*>(&addr), offsetof(sockaddr_un,sun_path)+1+n) ||
        listen(server, 1) || !QDBusConnection::systemBus().registerObject(path, this, QDBusConnection::ExportAllSlots)) {
        if (server >= 0) ::close(server);
        server = -1;
        return false;
    }
    listener = new QSocketNotifier(server, QSocketNotifier::Read, this);
    connect(listener, &QSocketNotifier::activated, this, &RadioLink::acceptController);
    auto watcher = new QDBusServiceWatcher("org.bluez", QDBusConnection::systemBus(),
                                            QDBusServiceWatcher::WatchForUnregistration, listener);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        registered = false;
        reset(); // ikernel retries the radio socket after BlueZ restarts.
    });
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, listener, [this] { disconnectPeer(); });
    env.insert("IDROID_BT_CONTROLLER", "panel");
    env.insert("IDROID_IAP_IN", "1");
    env.insert("IDROID_WIFI", "1");
    if (!env.contains("IDROID_CARPLAY_DISPLAY_UUID"))
        env.insert("IDROID_CARPLAY_DISPLAY_UUID", "b7e6c5a0-1111-4000-8000-000000000001");
    return true;
}

void RadioLink::stop() {
    reset();
    if (server >= 0) {
        QDBusConnection::systemBus().unregisterObject(path);
        delete listener;
        listener = nullptr;
        ::close(server);
        server = -1;
    }
    adapter.clear();
}

void RadioLink::acceptController() {
    int fd = accept4(server, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return;
    ucred cred{};
    socklen_t size = sizeof cred;
    if (controller || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) || cred.uid != getuid()) {
        ::close(fd);
        return;
    }
    controller = new QLocalSocket(this);
    if (!controller->setSocketDescriptor(fd)) { ::close(fd); reset(); return; }
    controller->setReadBufferSize(65536);
    connect(controller, &QLocalSocket::readyRead, this, &RadioLink::readCommands);
    connect(controller, &QLocalSocket::disconnected, this, &RadioLink::reset);
}

bool RadioLink::registerProfile() {
    if (registered) return true;
    QVariantMap options{{"Name", "iAP2"}, {"Role", "server"}, {"Channel", QVariant::fromValue(quint16(0))},
                        {"RequireAuthentication", true}, {"RequireAuthorization", true}};
    auto reply = call("/org/bluez", "org.bluez.ProfileManager1", "RegisterProfile",
                      {QVariant::fromValue(QDBusObjectPath(path)), uuid, options});
    registered = reply.type() == QDBusMessage::ReplyMessage;
    if (!registered) qWarning() << "BlueZ iAP registration failed" << reply.errorName() << reply.errorMessage();
    else qInfo("BlueZ iAP profile registered");
    return registered;
}

void RadioLink::reset() {
    if (controller) {
        controller->disconnect(this);
        controller->abort();
        controller->deleteLater();
        controller = nullptr;
    }
    input.clear();
    disconnectPeer();
    if (registered) {
        registered = false;
        call("/org/bluez", "org.bluez.ProfileManager1", "UnregisterProfile", {QVariant::fromValue(QDBusObjectPath(path))});
    }
}

bool RadioLink::fromBluez() {
    if (!calledFromDBus()) return false;
    auto owner = connection().interface()->serviceOwner("org.bluez");
    if (owner.isValid() && message().service() == owner.value()) return true;
    sendErrorReply(QDBusError::AccessDenied, "BlueZ only");
    return false;
}
void RadioLink::Release() {
    if (!fromBluez()) return;
    registered = false;
    reset();
}
void RadioLink::RequestDisconnection(const QDBusObjectPath& device) {
    if (fromBluez() && device.path() == devicePath) disconnectPeer();
}

namespace {
// Linux Bluetooth UAPI (BlueZ bluetooth.h, rfcomm.h, l2cap.h). Linux 6.12
// returns zero key_size for RFCOMM. Query the same BR/EDR link via SDP.
struct RfAddress { quint16 family; uchar mac[6], channel; };
struct L2Address { quint16 family, psm; uchar mac[6]; quint16 cid; uchar type; };
struct LinkInfo { quint16 handle; uchar deviceClass[3]; };
struct Security { uchar level, keySize; };

int linkKeySize(int rf, const QByteArray& peer) {
    RfAddress local{}, remote{};
    socklen_t n = sizeof local;
    if (getsockname(rf, reinterpret_cast<sockaddr*>(&local), &n) || n < 8 || local.family != AF_BLUETOOTH) return 0;
    n = sizeof remote;
    if (getpeername(rf, reinterpret_cast<sockaddr*>(&remote), &n) || n < 8 || remote.family != AF_BLUETOOTH ||
        peer.size() != 6 || memcmp(remote.mac, peer.constData(), 6)) return 0;
    const int fd = socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct Close { int fd; ~Close() { ::close(fd); } } cleanup{fd};
    L2Address addr{};
    addr.family = AF_BLUETOOTH;
    memcpy(addr.mac, local.mac, 6);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return 0;
    memcpy(addr.mac, remote.mac, 6);
    addr.psm = qToLittleEndian<quint16>(1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) {
        pollfd pending{fd, POLLOUT, 0};
        if (errno != EINPROGRESS || poll(&pending, 1, 450) != 1 || pending.revents != POLLOUT) return 0;
        int error = 0;
        n = sizeof error;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) || error) return 0;
    }
    LinkInfo a{}, b{};
    Security sec{};
    n = sizeof a;
    if (getsockopt(rf, 18, 2, &a, &n) || n < 2) return 0; // RFCOMM_CONNINFO
    n = sizeof b;
    if (getsockopt(fd, 6, 2, &b, &n) || n < 2 || a.handle != b.handle) return 0; // L2CAP_CONNINFO
    n = sizeof sec;
    if (getsockopt(fd, 274, 4, &sec, &n) || n != sizeof sec || sec.level < 2) return 0;
    return sec.keySize;
}
}

bool RadioLink::secure() {
    // Linux Bluetooth UAPI SOL_BLUETOOTH / BT_SECURITY, level >= MEDIUM.
    Security security{};
    socklen_t size = sizeof security;
    securityLevel = keySize = securityError = 0;
    if (rf < 0) return false;
    if (getsockopt(rf, 274, 4, &security, &size)) {
        securityError = errno;
        return false;
    }
    securityLevel = security.level;
    keySize = security.keySize;
    if (size == sizeof security && securityLevel >= 2 && !keySize) keySize = linkKeySize(rf, peer);
    return securityLevel >= 2 && keySize >= 7 && keySize <= 16;
}

void RadioLink::NewConnection(const QDBusObjectPath& device, const QDBusUnixFileDescriptor& socket,
                              const QVariantMap&) {
    if (!fromBluez()) return;
    qInfo("BlueZ iAP RFCOMM NewConnection received");
    if (!registered || !controller || rf >= 0 || !device.path().startsWith(adapter + "/dev_") || !socket.isValid()) {
        qWarning("BlueZ iAP RFCOMM rejected: profile or peer state unavailable");
        sendErrorReply("org.bluez.Error.Rejected", "Unavailable");
        return;
    }
    auto props = properties(device.path(), "org.bluez.Device1");
    auto mac = address(props);
    if (!props.value("Paired").toBool() || !props.value("Connected").toBool() || mac.isEmpty()) {
        qWarning("BlueZ iAP RFCOMM rejected: paired device state is incomplete");
        sendErrorReply("org.bluez.Error.Rejected", "Paired connection required");
        return;
    }
    peer = QByteArray::fromHex(mac);
    std::reverse(peer.begin(), peer.end());
    rf = fcntl(socket.fileDescriptor(), F_DUPFD_CLOEXEC, 0);
    if (!secure()) {
        if (rf >= 0) ::close(rf);
        rf = -1;
        peer.clear();
        qWarning("BlueZ iAP RFCOMM rejected: security probe errno=%d level=%d key_size=%d",
                 securityError, securityLevel, keySize);
        sendErrorReply("org.bluez.Error.Rejected", "Cannot verify RFCOMM security");
        return;
    }
    receivedBytes = guestPackets = 0;
    qInfo("BlueZ iAP RFCOMM accepted: security level=%d key_size=%d", securityLevel, keySize);
    devicePath = device.path();
    reader = new QSocketNotifier(rf, QSocketNotifier::Read, this);
    writer = new QSocketNotifier(rf, QSocketNotifier::Write, this);
    writer->setEnabled(false);
    connect(reader, &QSocketNotifier::activated, this, [this] {
        char data[512];
        int n = recv(rf, data, sizeof data, MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) { disconnectPeer(); return; }
        receivedBytes += static_cast<quint64>(n);
        mux.data(QByteArray(data,n));
        drain();
    });
    connect(writer, &QSocketNotifier::activated, this, &RadioLink::drain);
    timeout.start(6000);
    uint cls = props.value("Class").toUInt();
    send(hex("04040a") + peer + char(cls) + char(cls>>8) + char(cls>>16) + char(1));
}

void RadioLink::disconnectPeer(int reason) {
    if (rf < 0) return;
    qInfo("BlueZ iAP RFCOMM closed: accepted=%d reason=%d rx_bytes=%llu guest_packets=%llu mux_state=%d",
          accepted, reason, static_cast<unsigned long long>(receivedBytes),
          static_cast<unsigned long long>(guestPackets), mux.phase());
    timeout.stop();
    for (auto notifier : {reader, writer}) {
        notifier->setEnabled(false);
        notifier->deleteLater();
    }
    ::close(rf);
    rf = -1;
    if (reason) send(accepted ? hex("040504000100") + char(reason) : hex("04030b040100") + peer + hex("0100"));
    accepted = false;
    devicePath.clear();
    peer.clear();
    token.clear();
    mux = IapMux();
}

void RadioLink::send(const QByteArray& event) {
    if (!controller || event.isEmpty()) return;
    if (controller->bytesToWrite() > 65536 || controller->write(event) != event.size()) reset();
}

void RadioLink::drain() {
    QByteArray events;
    events.swap(mux.events);
    send(events);
    if (rf < 0) return;
    if (mux.closed() || mux.output.size() > 32768) { disconnectPeer(); return; }
    if (mux.ready()) timeout.stop();
    if (!mux.output.isEmpty()) {
        int n = ::send(rf, mux.output.constData(), mux.output.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) mux.output.remove(0, n);
        else if (!n || (errno != EAGAIN && errno != EINTR)) { disconnectPeer(); return; }
    }
    writer->setEnabled(!mux.output.isEmpty());
}

void RadioLink::readCommands() {
    input += controller->readAll();
    while (controller && !input.isEmpty()) {
        int op = uchar(input.at(0));
        if (op > 15) { reset(); return; }
        int header = op == 12 ? 3 : (op == 6 || op == 11) ? 2 : 1;
        if (input.size() < header) return;
        int n = header > 1 ? uchar(input.at(1)) : (op == 4 || op >= 14) ? 7 : op == 7 ? 6 : 0;
        if (header == 3) n += 256*uchar(input.at(2));
        if (n > 1012 || ((op == 11 || op == 12) && n < 5)) { reset(); return; }
        if (input.size() < header+n) return;
        QByteArray body = input.mid(header, n);
        input.remove(0, header+n);
        if (op == 13) {
            if (!registerProfile()) reset();
        } else if (op == 7) {
            send(hex("04030b040100") + body + hex("0100"));
        } else if (op == 4) {
            send(hex("043e13013e") + QByteArray(17, '\0'));
        } else if (op == 9) {
            disconnectPeer(22);
        } else if (op >= 14 && rf >= 0 && !accepted && body.left(6) == peer) {
            if (op == 15) { disconnectPeer(0); continue; }
            accepted = true;
            timeout.start(8000);
            mux.start();
            send(hex("04030b000100") + peer + hex("0100") + hex("04590500010001") + char(keySize));
            drain();
        } else if (accepted && (op == 11 || op == 12)) {
            ++guestPackets;
            mux.receive(body);
            drain();
        } else if (accepted && op == 10) {
            if (!secure()) { disconnectPeer(); continue; }
            send(hex("04590500010001") + char(keySize));
        } else if (accepted && op == 8) {
            // Session-local virtual HCI identifier. Physical pairing stays with BlueZ.
            QFile random("/dev/urandom");
            if (token.isEmpty() && random.open(QIODevice::ReadOnly)) token = random.read(16);
            if (!secure() || token.size() != 16 || !properties(devicePath, "org.bluez.Device1").value("Paired").toBool()) {
                disconnectPeer();
                continue;
            }
            send(hex("041817") + peer + token + char(4) + hex("040603000100"));
        }
    }
}
