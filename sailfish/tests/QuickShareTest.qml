// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import QtQuick.Window 2.2
Window {
    visible: false
    onVisibleChanged: if (visible) { hide(); Qt.quit() }
    width: 1032; height: 2272
    property var shareFiles: ["/mock/a", "/mock/b"]
    property int step: 0
    Loader { id: page; source: "QuickShare.qml"; anchors.fill: parent }
    Timer {
        interval: 100; repeat: true; running: true
        onTriggered: {
            var p = page.item
            if (!p || !p.ready || p.polling) return
            if (step === 0 && p.peers.length && !p.busy) { step++; p.sendFile("test") }
            else if (step === 1 && p.index === 1 && !p.busy) { step++; p.sendFile("test") }
            else if (step === 2 && p.index === 1 && p.message === "Mock failure") { step++; p.sendFile("test") }
            else if (step === 3 && p.job === "3" && p.message.indexOf("1234") >= 0) { step++; p.cancel() }
            else if (step === 4 && !p.busy && p.index === 1) { step++; p.sendFile("test") }
            else if (step === 5 && p.done && !p.busy && p.index === 2) { console.log("IFISH_SHARE_PASS"); Qt.quit() }
        }
    }
}
