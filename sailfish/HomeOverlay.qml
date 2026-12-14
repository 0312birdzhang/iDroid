// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.0
import Sailfish.Silica 1.0

Item {
    id: root
    property real positionX: Math.max(0, Math.min(1, savedHomeX))
    property real positionY: Math.max(0, Math.min(1, savedHomeY))
    property bool expanded: false
    property real buttonSize: Math.min(Theme.itemSizeSmall, root.width, Math.max(0, root.height - 2 * gap) / 3)
    property real gap: Theme.paddingSmall
    property real groupHeight: expanded ? 3 * buttonSize + 2 * gap : buttonSize
    property real groupX: positionX * Math.max(0, root.width - buttonSize)
    property real groupY: Math.min(positionY * (root.height - buttonSize), Math.max(0, root.height - groupHeight))
    function buttonY(index) { return groupY + index * (buttonSize + gap) }
    function updateRegion() {
        var rects = []
        for (var i = 0; i < (expanded ? 3 : 1); ++i)
            rects.push(Qt.rect(groupX, buttonY(i), buttonSize, buttonSize))
        homeOverlay.setButtonRects(rects)
    }
    onExpandedChanged: updateRegion()
    onGroupXChanged: updateRegion()
    onGroupYChanged: updateRegion()
    onButtonSizeChanged: updateRegion()
    onGapChanged: updateRegion()
    Component.onCompleted: updateRegion()

    Rectangle {
        id: button
        width: root.buttonSize
        height: root.buttonSize
        x: root.groupX
        y: root.groupY
        radius: width / 2
        color: touch.pressed ? "#dd505050" : "#bb202020"
        border.color: "#bbffffff"
        Label {
            anchors.centerIn: parent
            text: root.expanded ? "×" : "⋯"
            color: "white"
            font.pixelSize: button.width * 0.65
        }
        MouseArea {
            id: touch
            anchors.fill: parent
            property real initialX
            property real initialY
            property real pressX
            property real pressY
            property bool moved: false
            onPressed: {
                initialX = root.groupX
                initialY = root.groupY
                var p = mapToItem(root, mouse.x, mouse.y)
                pressX = p.x
                pressY = p.y
                moved = false
            }
            onPositionChanged: {
                if (!pressed) return
                var p = mapToItem(root, mouse.x, mouse.y)
                var dx = p.x - pressX
                var dy = p.y - pressY
                if (!moved && Math.sqrt(dx * dx + dy * dy) < Theme.paddingMedium) return
                moved = true
                root.positionX = Math.max(0, Math.min(1, (initialX + dx) / Math.max(1, root.width - root.buttonSize)))
                root.positionY = Math.max(0, Math.min(1, (initialY + dy) / Math.max(1, root.height - button.height)))
            }
            onReleased: if (moved) homeOverlay.savePosition(root.positionX, root.positionY)
            onClicked: if (!moved) root.expanded = !root.expanded
        }
    }

    Repeater {
        model: 2
        delegate: Rectangle {
            visible: root.expanded
            opacity: action.enabled ? 1 : 0.5
            property bool homeButton: index === 1
            width: root.buttonSize
            height: width
            x: root.groupX
            y: root.buttonY(index + 1)
            radius: width / 2
            color: action.pressed ? "#dd505050" : "#bb202020"
            border.color: "#bbffffff"

            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.44
                height: width
                radius: width * 0.24
                color: "transparent"
                border.width: Math.max(2, width / 12)
                border.color: "white"
                visible: homeButton
            }
            Column {
                anchors.centerIn: parent
                visible: !homeButton
                Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "↓"
                    font.pixelSize: button.width * 0.29
                    color: "white"
                }
                Label {
                    text: "IPA"
                    font.pixelSize: button.width * 0.23
                    color: "white"
                }
            }
            MouseArea {
                id: action
                anchors.fill: parent
                enabled: homeButton || ipaAvailable
                onClicked: {
                    if (homeButton) {
                        homeOverlay.goHome()
                    } else {
                        root.expanded = false
                        homeOverlay.openIpaPicker()
                    }
                }
            }
        }
    }
}
