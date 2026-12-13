// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.0
import Sailfish.Silica 1.0

Item {
    id: root
    property real positionX: Math.max(0, Math.min(1, savedHomeX))
    property real positionY: Math.max(0, Math.min(1, savedHomeY))
    function updateRegion() {
        homeOverlay.setButtonRect(button.x, button.y, button.width)
    }
    Component.onCompleted: updateRegion()

    Rectangle {
        id: button
        width: Math.min(Theme.itemSizeSmall, root.width, root.height)
        height: width
        x: root.positionX * Math.max(0, root.width - width)
        y: root.positionY * Math.max(0, root.height - height)
        radius: width / 2
        color: touch.pressed ? "#dd505050" : "#bb202020"
        border.color: "#bbffffff"
        onXChanged: root.updateRegion()
        onYChanged: root.updateRegion()
        onWidthChanged: root.updateRegion()
        Rectangle {
            anchors.centerIn: parent
            width: Math.round(button.width * 0.44)
            height: width
            radius: width / 4
            color: "transparent"
            border.width: Math.max(2, Math.round(button.width / 24))
            border.color: "white"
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
                initialX = button.x
                initialY = button.y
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
                root.positionX = Math.max(0, Math.min(1, (initialX + dx) / Math.max(1, root.width - button.width)))
                root.positionY = Math.max(0, Math.min(1, (initialY + dy) / Math.max(1, root.height - button.height)))
            }
            onReleased: if (moved) homeOverlay.savePosition(root.positionX, root.positionY)
            onClicked: if (!moved) homeOverlay.goHome()
        }
    }
}
