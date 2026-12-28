// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import QtTest 1.1
import QtQuick.Window 2.2
import ".."

Item {
    width: 720
    height: 1280
    property real savedHomeX: 0.9
    property real savedHomeY: 0.3
    property bool panelConnected: true
    property bool managedSession: true
    property bool ipaAvailable: true
    property bool guestPlaying: false
    property bool watchAvailable: false
    property bool overlayVisible: false
    property string ipaAction: "IPA"
    property string lastAction
    property var rects
    property QtObject homeOverlay: QtObject {
        signal networkChanged(string description)
        signal outputsChanged(var outputs)
        signal outputFailed()
        function refreshNetwork() { networkChanged("Wi-Fi") }
        function refreshOutputs() { outputsChanged([{name: "speaker", active: true}]) }
        function setButtonRects(regions) { rects = regions }
        function savePosition(x, y) { lastAction = "save" }
        function goHome() { lastAction = "home" }
        function guestAction(key) { lastAction = key; return true }
        function openIpaPicker() { lastAction = "ipa" }
        function startWatch() { lastAction = "watch"; return true }
        function relaunch(restart) { lastAction = restart ? "restart" : "switch"; return true }
    }
    Window {
        width: 720
        height: 1280
        HomeOverlay { id: menu; width: 720; height: 1280 }
    }
    TestCase {
        name: "Overlay"
        when: true
        function openMenu() {
            wait(60)
            mouseClick(menu, menu.groupX + menu.buttonSize / 2, menu.groupY + menu.buttonSize / 2)
            compare(menu.expanded, true)
            compare(rects[0].width, menu.width)
            compare(menu.network, "Wi-Fi")
        }
        function tap(index, delay) {
            var x = menu.width / 2 + (index % 3 - 1) * menu.unit
            var y = menu.height / 2 + (Math.floor(index / 3) - 1.4) * menu.unit
            mousePress(menu, x, y)
            wait(delay || 20)
            mouseRelease(menu, x, y)
        }
        function test_watch() {
            watchAvailable = true
            compare(menu.rows, 5)
            compare(menu.actions[12][0], "watch")
            menu.activate("watch")
            compare(lastAction, "watch")
            watchAvailable = false
            compare(menu.rows, 4)
        }
        function test_controls() {
            for (var i = 0; i < 8; ++i) {
                openMenu()
                tap(i)
                compare(lastAction, menu.actions[i][0])
                compare(menu.expanded, false)
                compare(rects[0].width, menu.buttonSize)
            }
            openMenu()
            tap(4, 1100)
            compare(lastAction, "N")
            openMenu()
            tap(8)
            verify(menu.audio)
            compare(menu.outputs.length, 1)
            mouseClick(menu, 5, 5)
            verify(!menu.expanded)
            openMenu()
            tap(9)
            verify(menu.keepAwake)
            tap(10)
            verify(menu.confirmSwitch)
            mouseClick(menu, 5, 5)
            openMenu()
            tap(11, 300)
            compare(lastAction, "N")
            var x = menu.width / 2 + menu.unit
            var y = menu.height / 2 + 1.6 * menu.unit
            mousePress(menu, x, y)
            wait(100)
            menu.expanded = false // same cancellation path as losing focus or a second contact
            wait(1550)
            mouseRelease(menu, x, y)
            compare(lastAction, "N")
            openMenu()
            tap(11, 1700)
            compare(lastAction, "restart")
            menu.expanded = false
        }
        function test_handle() {
            var x = menu.groupX + menu.buttonSize / 2
            var y = menu.groupY + menu.buttonSize / 2
            mousePress(menu, x, y)
            wait(1100)
            mouseRelease(menu, x, y)
            compare(lastAction, "home")
            verify(!menu.expanded)
            mousePress(menu, x, y)
            mouseMove(menu, x - 180, y + 100, 50, Qt.LeftButton)
            mouseRelease(menu, x - 180, y + 100)
            compare(lastAction, "save")
            verify(menu.positionX < savedHomeX && menu.positionY > savedHomeY)
            verify(!menu.expanded)
            menu.width = 1280
            menu.height = 720
            openMenu()
            compare(menu.columns, 4)
            mouseClick(menu, menu.width / 2 - 1.5 * menu.unit, menu.height / 2 - menu.unit)
            compare(lastAction, "back")
            verify(!menu.expanded)
        }
    }
}
