// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0
import Nemo.KeepAlive 1.2

Item {
    id: root
    Loader {
        id: mediaControls
        active: false
        source: "GuestPlayer.qml"
        property bool playing: guestPlaying
        onPlayingChanged: if (playing) active = true
    }
    property real positionX: Math.max(0, Math.min(1, savedHomeX))
    property real positionY: Math.max(0, Math.min(1, savedHomeY))
    property bool expanded: false
    property bool audio: false
    property bool confirmSwitch: false
    property bool keepAwake: false
    property string network: "…"
    property string errorText
    property var outputs: []
    property string requestedOutput
    readonly property real buttonSize: Math.min(Theme.itemSizeSmall, width, height)
    readonly property real groupX: positionX * Math.max(0, width - buttonSize)
    readonly property real groupY: positionY * Math.max(0, height - buttonSize)
    readonly property int columns: width > height ? 4 : 3
    readonly property int rows: Math.ceil(actions.length / columns)
    readonly property real unit: Math.max(16, Math.min(Theme.itemSizeLarge * 1.26,
        width / (columns + 0.55), height / (rows + 1.35)))
    readonly property var actions: [
        ["back", "back", qsTr("Back")], ["home", "home", qsTr("Home")],
        ["switcher", "media-albums", qsTr("Switcher")],
        ["E", "gesture", qsTr("AssistiveTouch")], ["C", "levels", qsTr("Controls")],
        ["ipa", "device-download", ipaAction], ["W", "wlan-4", "Wi-Fi"],
        ["L", "location", qsTr("Location")], ["audio", "speaker", qsTr("Audio out")],
        ["awake", "display", qsTr("Stay awake")], ["switch", "service-devices", qsTr("Systems")],
        ["restart", "refresh", qsTr("Restart")]
    ].concat(watchAvailable ? [["watch", "watch", qsTr("Watch")]] : [])
    function updateRegion() {
        homeOverlay.setButtonRects([expanded ? Qt.rect(0, 0, width, height)
                                             : Qt.rect(groupX, groupY, buttonSize, buttonSize)])
    }
    function report(message) {
        errorText = message
        clearError.restart()
    }
    function activate(key) {
        if (key === "watch") {
            if (homeOverlay.startWatch()) expanded = false
            else report(qsTr("Cannot start Watch"))
            return
        }
        if (key === "audio") {
            audio = true
            homeOverlay.refreshOutputs()
            return
        }
        if (key === "awake") {
            keepAwake = !keepAwake
            return
        }
        if (key === "switch" && !confirmSwitch) {
            confirmSwitch = true
            return
        }
        if (key === "restart" || key === "switch") {
            if (!homeOverlay.relaunch(key === "restart")) report(qsTr("Cannot restart service"))
            return
        }
        if (key === "ipa") {
            expanded = false
            homeOverlay.openIpaPicker()
            return
        }
        if (!panelConnected || (key !== "home" && !homeOverlay.guestAction(key))) {
            report(qsTr("Guest not ready"))
            return
        }
        if (key === "home") homeOverlay.goHome()
        expanded = false
    }
    onAudioChanged: if (!audio) requestedOutput = ""
    onExpandedChanged: {
        updateRegion()
        audio = false
        confirmSwitch = false
        errorText = ""
        if (expanded) homeOverlay.refreshNetwork()
    }
    onGroupXChanged: updateRegion()
    onGroupYChanged: updateRegion()
    onWidthChanged: updateRegion()
    onHeightChanged: updateRegion()
    Component.onCompleted: updateRegion()
    DisplayBlanking { preventBlanking: root.keepAwake && overlayVisible }
    Timer { id: clearError; interval: 2500; onTriggered: root.errorText = "" }
    Timer {
        running: root.expanded
        repeat: true
        interval: 2000
        onTriggered: {
            homeOverlay.refreshNetwork()
            if (root.audio) homeOverlay.refreshOutputs()
        }
    }
    Connections {
        target: homeOverlay
        onNetworkChanged: root.network = description
        onOutputsChanged: {
            root.outputs = outputs
            if (root.requestedOutput) {
                for (var i = 0; i < outputs.length; ++i) {
                    if (outputs[i].name === root.requestedOutput && outputs[i].active) {
                        root.requestedOutput = ""
                        break
                    }
                }
            }
        }
        onOutputFailed: {
            root.requestedOutput = ""
            root.report(qsTr("Output unavailable"))
        }
    }
    Timer {
        id: routeCheck
        interval: 3200
        onTriggered: if (root.requestedOutput && root.audio) {
            root.requestedOutput = ""
            root.report(qsTr("Output unchanged"))
        }
    }

    Rectangle {
        id: handle
        visible: !root.expanded
        width: root.buttonSize
        height: width
        x: root.groupX
        y: root.groupY
        radius: width * 0.31
        color: "#e6171c26"
        opacity: touch.pressed ? 1 : 0.72
        Behavior on opacity { NumberAnimation { duration: 140 } }
        Repeater {
            model: 3
            Rectangle {
                anchors.centerIn: parent
                width: handle.width * (0.78 - index * 0.16)
                height: width
                radius: width / 2
                color: index === 2 && root.keepAwake ? "#79eddf" : "white"
                opacity: index === 2 ? 1 : 0.32
            }
        }
        MouseArea {
            id: touch
            anchors.fill: parent
            property real initialX
            property real initialY
            property real pressX
            property real pressY
            property bool moved: false
            property bool held: false
            onPressed: {
                initialX = root.groupX
                initialY = root.groupY
                var p = mapToItem(root, mouse.x, mouse.y)
                pressX = p.x
                pressY = p.y
                moved = held = false
            }
            onPositionChanged: {
                if (!pressed || held) return
                var p = mapToItem(root, mouse.x, mouse.y)
                var dx = p.x - pressX
                var dy = p.y - pressY
                if (!moved && Math.sqrt(dx * dx + dy * dy) < Theme.paddingMedium) return
                moved = true
                root.positionX = Math.max(0, Math.min(1, (initialX + dx) / Math.max(1, root.width - handle.width)))
                root.positionY = Math.max(0, Math.min(1, (initialY + dy) / Math.max(1, root.height - handle.height)))
            }
            onPressAndHold: if (!moved) { held = true; homeOverlay.goHome() }
            onReleased: if (moved) homeOverlay.savePosition(root.positionX, root.positionY)
            onClicked: if (!moved && !held) root.expanded = true
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: root.expanded
        color: "#55060a11"
        MouseArea { anchors.fill: parent; onClicked: root.expanded = false }
        Rectangle {
            id: card
            anchors.centerIn: parent
            width: (root.columns + 0.24) * root.unit
            height: (root.rows + 1.06) * root.unit
            radius: root.unit * 0.26
            color: "#f51a202c"
            border.color: "#42ffffff"
            MouseArea { anchors.fill: parent }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.unit * 0.13
                width: parent.width - root.unit * 0.3
                height: root.unit * 0.42
                radius: height / 2
                color: "#1721d8cf"
                Label {
                    anchors.centerIn: parent
                    width: parent.width * 0.94
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: root.unit * 0.15
                    elide: Text.ElideRight
                    color: root.errorText ? "#ffb2ac" : "#95e8dc"
                    text: root.errorText || (root.audio ? qsTr("Sailfish audio output") : "Sailfish · " + root.network)
                }
            }
            Grid {
                id: grid
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.unit * 0.63
                columns: root.columns
                visible: !root.audio && !root.confirmSwitch
                Repeater {
                    model: root.actions
                    delegate: MouseArea {
                        id: tile
                        property string key: modelData[0]
                        property bool held: false
                        property real progress: 0
                        property bool selected: key === "awake" && root.keepAwake
                        width: root.unit
                        height: width
                        enabled: key === "ipa" ? ipaAvailable : key === "switch" || key === "restart" ? managedSession : true
                        opacity: enabled ? 1 : 0.36
                        onPressed: {
                            held = false
                            if (key === "restart") hold.start()
                        }
                        onPressAndHold: if (key === "C") { held = true; root.activate("N") }
                        onClicked: {
                            if (held) return
                            if (key === "restart") root.report(qsTr("Hold for 1.5 s to restart"))
                            else root.activate(key)
                        }
                        function cancelHold() { hold.stop(); progress = 0 }
                        onReleased: cancelHold()
                        onCanceled: cancelHold()
                        onExited: cancelHold()
                        onVisibleChanged: if (!visible) cancelHold()
                        NumberAnimation {
                            id: hold
                            target: tile; property: "progress"; from: 0; to: 1; duration: 1500
                            onStopped: if (tile.progress === 1 && tile.pressed && tile.containsMouse && tile.visible) {
                                tile.held = true
                                root.activate("restart")
                            }
                        }
                        Rectangle {
                            anchors.centerIn: parent
                            width: parent.width * 0.92
                            height: width
                            radius: width * 0.21
                            color: tile.pressed ? "#485669" : tile.selected ? "#26635f" : "#2a3342"
                            Image {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: root.unit * 0.105
                                width: root.unit * 0.41
                                height: width
                                source: "image://theme/icon-m-" + modelData[1] + "?" + (tile.key === "restart" ? "#ff978e" : "#f4f7ff")
                            }
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: root.unit * 0.58
                                width: parent.width * 0.94
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: root.unit * 0.155
                                minimumPixelSize: root.unit * 0.095
                                fontSizeMode: Text.HorizontalFit
                                color: tile.key === "restart" ? "#ffaaa3" : "white"
                                text: modelData[2]
                            }
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: parent.height * 0.88
                                width: parent.width * 0.75 * tile.progress
                                height: root.unit * 0.032
                                radius: height / 2
                                color: "#ff978e"
                            }
                        }
                    }
                }
            }
            ListView {
                visible: root.audio
                anchors.horizontalCenter: parent.horizontalCenter
                y: grid.y
                width: parent.width - root.unit * 0.32
                height: grid.height
                clip: true
                model: root.outputs
                delegate: MouseArea {
                    width: ListView.view.width
                    height: root.unit * 0.7
                    onClicked: if (!modelData.active) {
                        root.requestedOutput = modelData.name
                        routeCheck.restart()
                        homeOverlay.preferOutput(modelData.name)
                    }
                    Label {
                        anchors.centerIn: parent
                        font.pixelSize: root.unit * 0.18
                        color: modelData.active ? "#95e8dc" : "white"
                        text: (modelData.active ? "✓  " : "") + (modelData.name === "speaker" ? qsTr("Speaker") :
                              modelData.name === "earpiece" ? qsTr("Earpiece") : modelData.name)
                    }
                }
                Label {
                    visible: !root.outputs.length
                    anchors.centerIn: parent
                    font.pixelSize: root.unit * 0.16
                    text: qsTr("No available outputs")
                }
            }
            Column {
                visible: root.confirmSwitch
                anchors.centerIn: parent
                width: parent.width - root.unit * 0.3
                spacing: root.unit * 0.3
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Stop guest and select a system?")
                    font.pixelSize: root.unit * 0.18
                    color: "white"
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: root.unit * 1.9
                    height: root.unit * 0.55
                    radius: height / 2
                    color: "#26635f"
                    Label { anchors.centerIn: parent; text: qsTr("Continue"); color: "white"; font.pixelSize: root.unit * 0.18 }
                    MouseArea { anchors.fill: parent; onClicked: root.activate("switch") }
                }
            }
            MouseArea {
                anchors.bottom: parent.bottom
                width: parent.width
                height: root.unit * 0.44
                onClicked: { root.audio = false; root.confirmSwitch = false }
                Label {
                    anchors.centerIn: parent
                    color: "#b9c7d9"
                    horizontalAlignment: Text.AlignHCenter
                    width: parent.width - root.unit * 0.2
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: root.unit * 0.095
                    font.pixelSize: root.unit * 0.14
                    text: root.audio || root.confirmSwitch ? qsTr("‹  Back") : qsTr("Hold Controls for notifications")
                }
            }
        }
    }
}
