// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Nemo.DBus 2.0

ApplicationWindow {
    id: window
    property bool chinese: Qt.locale().name.indexOf("zh") === 0
    function tr(en, zh) { return chinese ? zh : en }
    property int index: 0
    property bool busy: false
    property bool ready: false
    property bool polling: false
    property bool discovering: false
    property var peers: []
    property string job: ""
    property string message: ""
    property real progress: 0
    property bool done: index === shareFiles.length
    property bool cancelled: false
    property bool lost: false

    DBusInterface {
        id: service
        bus: DBus.SessionBus
        service: "org.sailfishos.QuickShare"
        iface: "org.sailfishos.QuickShare"
        path: "/org/sailfishos/QuickShare"
    }
    function requestError(text) {
        polling = false
        message = String(text)
        if (job.length === 0) busy = false
        else lost = true
    }
    function poll() {
        if (polling || done || (busy && !job)) return
        polling = true
        if (job) {
            var expected = job
            service.call("GetJob", [job], function(result) {
                if (job !== expected) return
                polling = false
                lost = false
                var status = JSON.parse(result)
                progress = status.progress || 0
                if (status.state === "running") {
                    message = status.pin ? "PIN  " + status.pin : tr("Sending…", "正在发送…")
                    return
                }
                if (status.state === "finished") {
                    index++
                    message = done ? tr("Sent", "已发送") : tr("Sent. Choose a device for the next file.", "已发送，请为下一个文件选择设备。")
                } else {
                    message = status.state === "canceled" ? tr("Cancelled", "已取消") : (status.error || tr("Send failed", "发送失败"))
                }
                busy = false
                job = ""
                peers = []
            }, requestError)
        } else {
            service.call("GetStatus", [], function(result) {
                polling = false
                var status = JSON.parse(result)
                ready = status.ready
                discovering = status.discovering
                peers = ready ? status.peers : []
                if (!ready) message = status.error || tr("Quick Share unavailable", "Quick Share 不可用")
            }, requestError)
        }
    }
    function sendFile(peer) {
        if (busy || done || !ready) return
        busy = true
        cancelled = false
        progress = 0
        message = tr("Starting…", "正在启动…")
        service.call("Send", [shareFiles[index], peer], function(id) {
            job = id
            if (cancelled) cancel()
            else poll()
        }, requestError)
    }
    function cancel() {
        cancelled = true
        if (job) service.call("Cancel", [job], poll, requestError)
    }
    Timer { interval: 1000; repeat: true; running: !window.done; triggeredOnStart: true; onTriggered: window.poll() }
    initialPage: Component {
        Page {
            allowedOrientations: Orientation.All
            SilicaFlickable {
                anchors.fill: parent
                contentHeight: column.height + Theme.paddingLarge
                VerticalScrollDecorator {}
                Column {
                    id: column
                    width: parent.width
                    spacing: Theme.paddingLarge
                    PageHeader { title: "Quick Share" }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2*x
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: window.done ? "" : (window.index + 1) + " / " + shareFiles.length + "   " + shareFiles[window.index].split("/").pop()
                    }
                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2*x
                        text: window.message || window.tr("Choose a device to send this file.", "选择接收此文件的设备。")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.highlightColor
                    }
                    ProgressBar { visible: window.busy; width: parent.width; value: window.progress }
                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: !window.done && !window.busy
                        enabled: window.ready && !window.discovering
                        text: window.discovering ? window.tr("Searching…", "正在搜索…") : window.tr("Find devices", "搜索设备")
                        onClicked: service.call("Discover", [], window.poll, window.requestError)
                    }
                    Repeater {
                        model: window.busy || window.done ? [] : window.peers
                        delegate: BackgroundItem {
                            width: column.width
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                x: Theme.horizontalPageMargin
                                width: parent.width - 2*x
                                text: modelData.name
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                            onClicked: window.sendFile(modelData.id)
                        }
                    }
                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: window.busy && !window.lost ? window.tr("Cancel transfer", "取消传输") : window.tr("Return to iOS", "返回 iOS")
                        onClicked: window.busy && !window.lost ? window.cancel() : shareBridge.dismiss()
                    }
                }
            }
        }
    }
}
