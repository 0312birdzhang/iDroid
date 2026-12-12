// SPDX-License-Identifier: GPL-3.0-or-later

#include "camera-link.h"

#include <QDebug>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>
#include <QtEndian>

#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <memory>

namespace {

constexpr char rearRequest = 5;
constexpr char frontRequest = 7;
constexpr char shutterRequest = 1;
constexpr int previewWidth = 1280;
constexpr int previewHeight = 720;
constexpr int frameHeaderSize = 9;

// Gst droidcamsrc supplies VU pairs. The guest's NV12 stream expects UV.
void copyPlane(const uchar* input, int stride, int width, int height, uchar* output,
               int components, int angle) {
    int columnStep = components;
    int rowStep = width * components;
    switch (angle) {
    case 90:
        output += (height - 1) * components;
        columnStep = height * components;
        rowStep = -components;
        break;
    case 180:
        output += (width * height - 1) * components;
        columnStep = -components;
        rowStep = -rowStep;
        break;
    case 270:
        output += (width - 1) * height * components;
        columnStep = -height * components;
        rowStep = components;
        break;
    default:
        break;
    }
    for (int y = 0; y < height; ++y) {
        const uchar* row = input + y * stride;
        uchar* out = output + y * rowStep;
        if (angle == 0 && components == 1) {
            std::memcpy(out, row, width);
        } else if (components == 1) {
            for (int x = 0; x < width; ++x) out[x * columnStep] = row[x];
        } else {
            for (int x = 0; x < width; ++x) {
                out[x * columnStep] = row[x * 2 + 1];
                out[x * columnStep + 1] = row[x * 2];
            }
        }
    }
}

} // namespace

CameraLink::CameraLink() : server(new QLocalServer(this)), frameTimer(new QTimer(this)) {
    server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(server, &QLocalServer::newConnection, this, &CameraLink::acceptConnections);
    frameTimer->setInterval(16);
    connect(frameTimer, &QTimer::timeout, this, &CameraLink::sendFrame);
}

CameraLink::~CameraLink() {
    server->close();
    stopStream();
}

QJsonObject CameraLink::discover() {
    if (!gst_init_check(nullptr, nullptr, nullptr)) return {};
    GstElement* source = gst_element_factory_make("droidcamsrc", nullptr);
    if (!source) return {};
    QJsonObject inventory;
    GObjectClass* type = G_OBJECT_GET_CLASS(source);
    auto* devices = g_object_class_find_property(type, "camera-device");
    if (devices && G_IS_PARAM_SPEC_INT(devices)
        && g_object_class_find_property(type, "sensor-direction")
        && g_object_class_find_property(type, "sensor-orientation")) {
        const auto* range = G_PARAM_SPEC_INT(devices);
        for (int index = range->minimum; index <= range->maximum && inventory.size() < 2; ++index) {
            int facing = -1;
            int mount = 0;
            g_object_set(source, "camera-device", index, nullptr);
            g_object_get(source, "sensor-direction", &facing, "sensor-orientation", &mount, nullptr);
            if (facing < 0 || facing > 1 || lenses[facing].index >= 0) continue;
            lenses[facing].index = index;
            lenses[facing].rotation = mount >= 0 && mount <= 270 && mount % 90 == 0 ? (mount + 270) % 360 : 0;
            // iOS requires an optical description to build its capture graph. In NULL,
            // droidcamsrc can enumerate lenses without supplying calibrated optics.
            inventory.insert(facing ? QStringLiteral("Front Camera") : QStringLiteral("Back Camera"),
                QJsonObject{{QStringLiteral("width"), previewWidth}, {QStringLiteral("height"), previewHeight},
                            {QStringLiteral("PixelSize"), 1.4}, {QStringLiteral("FocalLength"), facing ? 2.8 : 4.0},
                            {QStringLiteral("LensFNumber"), 2.0}, {QStringLiteral("hasAutoFocus"), false}});
        }
    }
    gst_object_unref(source);
    return inventory;
}

bool CameraLink::listen(const QString& path) {
    return server->listen(path);
}

void CameraLink::setVisible(bool value) {
    visible = value;
    if (!visible) stopStream();
}

void CameraLink::acceptConnections() {
    while (auto* peer = server->nextPendingConnection()) {
        ucred credentials{};
        socklen_t bytes = sizeof credentials;
        if (!visible || getsockopt(peer->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &bytes) != 0
            || credentials.uid != getuid()) {
            peer->abort();
            peer->deleteLater();
            continue;
        }
        peer->setReadBufferSize(16);
        connect(peer, &QLocalSocket::readyRead, this, [this, peer] { readRequest(peer); });
        connect(peer, &QLocalSocket::disconnected, this, [this, peer] {
            if (peer == client) stopStream();
            peer->deleteLater();
        });
        QTimer::singleShot(4000, peer, [this, peer] {
            if (peer != client) peer->abort();
        });
        readRequest(peer);
    }
}

void CameraLink::readRequest(QLocalSocket* peer) {
    if (!peer->bytesAvailable()) return;
    if (peer != client) {
        char mode = 0;
        if (!peer->getChar(&mode) || !visible || (mode != rearRequest && mode != frontRequest)
            || lenses[mode == frontRequest].index < 0) {
            peer->abort();
            return;
        }
        stopStream();
        client = peer;
        if (!startStream(lenses[mode == frontRequest])) {
            stopStream();
            return;
        }
    }
    char command = 0;
    while (peer->getChar(&command)) {
        if (command != shutterRequest) {
            stopStream();
            return;
        }
        pendingPhotos = qMin(pendingPhotos + 1, 4);
    }
}

bool CameraLink::startStream(const Lens& lens) {
    const QByteArray graph = QStringLiteral(
        "droidcamsrc name=source camera-device=%1 source.vfsrc ! appsink name=video sync=false max-buffers=1 drop=true"
        ).arg(lens.index).toLatin1();
    GError* error = nullptr;
    pipeline = gst_parse_launch(graph.constData(), &error);
    if (error) {
        qWarning("iOS camera: %s", error->message);
        g_error_free(error);
        return false;
    }
    if (!pipeline) return false;
    sink = gst_bin_get_by_name(GST_BIN(pipeline), "video");
    bus = gst_element_get_bus(pipeline);
    if (!sink || !bus) return false;
    GstCaps* caps = gst_caps_from_string(
        "video/x-raw,format=NV21,width=1280,height=720;"
        "video/x-raw,format=NV21,width=(int)[2,1920],height=(int)[2,1080]");
    gst_app_sink_set_caps(GST_APP_SINK(sink), caps);
    gst_caps_unref(caps);
    rotation = lens.rotation;
    frameDeadline.start();
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        qWarning("iOS camera: could not start Sailfish camera %d", lens.index);
        return false;
    }
    qInfo("iOS camera: opened Sailfish camera %d", lens.index);
    frameTimer->start();
    return true;
}

void CameraLink::stopStream() {
    frameTimer->stop();
    QLocalSocket* peer = client;
    client = nullptr;
    if (peer) {
        peer->abort();
        peer->deleteLater();
    }
    if (pipeline) gst_element_set_state(pipeline, GST_STATE_NULL);
    if (bus) gst_object_unref(bus);
    if (sink) gst_object_unref(sink);
    if (pipeline) gst_object_unref(pipeline);
    bus = nullptr;
    sink = nullptr;
    pipeline = nullptr;
    streamSize = QSize();
    pendingPhotos = 0;
    if (previews || photos)
        qInfo("iOS camera: closed after %u preview frames and %u still frames", previews, photos);
    previews = photos = 0;
}

void CameraLink::sendFrame() {
    if (!client) return;
    using Message = std::unique_ptr<GstMessage, decltype(&gst_message_unref)>;
    Message message(gst_bus_pop_filtered(bus, GstMessageType(GST_MESSAGE_ERROR | GST_MESSAGE_EOS)), gst_message_unref);
    if (message) {
        if (GST_MESSAGE_TYPE(message.get()) == GST_MESSAGE_ERROR) {
            GError* error = nullptr;
            gst_message_parse_error(message.get(), &error, nullptr);
            if (error) {
                qWarning("iOS camera: %s", error->message);
                g_error_free(error);
            }
        }
        stopStream();
        return;
    }
    using Sample = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;
    Sample sample(gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 0), gst_sample_unref);
    if (!sample) {
        if (frameDeadline.elapsed() > 6000) {
            qWarning("iOS camera: Sailfish did not deliver a preview frame");
            stopStream();
        }
        return;
    }
    frameDeadline.restart();
    if (client->bytesToWrite()) return;
    GstVideoInfo info;
    if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample.get()))
        || GST_VIDEO_INFO_FORMAT(&info) != GST_VIDEO_FORMAT_NV21) {
        qWarning("iOS camera: unsupported Sailfish preview format");
        stopStream();
        return;
    }
    const int width = GST_VIDEO_INFO_WIDTH(&info);
    const int height = GST_VIDEO_INFO_HEIGHT(&info);
    if (width < 2 || height < 2 || ((width | height) & 1)
        || qint64(width) * height > 4096 * 3072) {
        qWarning("iOS camera: invalid preview size %dx%d", width, height);
        stopStream();
        return;
    }
    const QSize size = rotation == 90 || rotation == 270 ? QSize(height, width) : QSize(width, height);
    if (streamSize.isValid() && streamSize != size) {
        qWarning("iOS camera: preview geometry changed");
        stopStream();
        return;
    }
    GstVideoFrame frame;
    if (!gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample.get()), GST_MAP_READ)) return;
    const int pixels = width * height;
    QByteArray packet(frameHeaderSize + pixels * 3 / 2, '\0');
    auto* bytes = reinterpret_cast<uchar*>(packet.data());
    const bool still = pendingPhotos > 0;
    bytes[0] = still ? 1 : 0;
    qToLittleEndian<quint64>(gst_util_get_timestamp(), bytes + 1);
    copyPlane(static_cast<const uchar*>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)),
              GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0), width, height, bytes + frameHeaderSize, 1, rotation);
    copyPlane(static_cast<const uchar*>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 1)),
              GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 1), width / 2, height / 2, bytes + frameHeaderSize + pixels, 2, rotation);
    gst_video_frame_unmap(&frame);
    if (!streamSize.isValid()) {
        streamSize = size;
        uchar dimensions[16];
        qToLittleEndian<quint32>(size.width(), dimensions);
        qToLittleEndian<quint32>(size.height(), dimensions + 4);
        // Like upstream's preview-only fallback, a shutter request uses the next frame.
        std::memcpy(dimensions + 8, dimensions, 8);
        client->write(reinterpret_cast<const char*>(dimensions), sizeof dimensions);
        qInfo("iOS camera: streaming %dx%d previews", size.width(), size.height());
    }
    if (client->write(packet) != packet.size()) {
        stopStream();
        return;
    }
    if (still) {
        --pendingPhotos;
        ++photos;
    } else {
        ++previews;
    }
}
