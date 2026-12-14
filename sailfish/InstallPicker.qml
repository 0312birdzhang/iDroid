// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import QtQuick.Window 2.2
import Qt.labs.folderlistmodel 2.1

Rectangle {
    id: root
    color: "#101820"
    readonly property bool zh: Qt.locale().name.indexOf("zh") === 0
    readonly property int unit: Math.round(Math.min(width / 20, height / 16, Math.max(32, Screen.pixelDensity * 3)))
    property bool browsing: false
    property url location: ipaDownloads

    FolderListModel {
        id: entries
        folder: root.location
        showDirs: root.browsing
        showFiles: !root.browsing
        showOnlyReadable: true
        nameFilters: ["*.[iI][pP][aA]"]
        sortField: FolderListModel.Name
        onCountChanged: list.positionViewAtBeginning()
    }

    Column {
        id: header
        width: parent.width
        topPadding: root.unit
        Text {
            x: root.unit
            width: parent.width - 2 * x
            font.pixelSize: root.unit * 1.2
            color: "white"
            text: root.browsing ? (root.zh ? "浏览文件夹" : "Browse folders")
                                : (root.zh ? "选择 IPA 文件" : "Select IPA file")
        }
        Text {
            x: root.unit
            width: parent.width - 2 * x
            font.pixelSize: root.unit * 0.78
            color: "#c2d8eb"
            elide: Text.ElideLeft
            textFormat: Text.PlainText
            text: decodeURIComponent(root.location.toString().replace(/^file:\/\//, ""))
        }
        Row {
            width: parent.width
            Repeater {
                model: root.zh ? ["上一级", "下载", root.browsing ? "显示 IPA" : "浏览文件夹"]
                               : ["Up", "Downloads", root.browsing ? "Show IPA" : "Folders"]
                delegate: Rectangle {
                    width: header.width / 3
                    height: root.unit * 2.5
                    color: action.pressed ? "#375573" : "#203346"
                    Text {
                        anchors.centerIn: parent
                        text: modelData
                        color: "#a9dcff"
                        font.pixelSize: root.unit * 0.8
                    }
                    MouseArea {
                        id: action
                        anchors.fill: parent
                        onClicked: {
                            if (index === 2) root.browsing = !root.browsing
                            else {
                                if (index === 1) root.location = ipaDownloads
                                else if (entries.parentFolder.toString()) root.location = entries.parentFolder
                                root.browsing = false
                            }
                        }
                    }
                }
            }
        }
    }
    ListView {
        id: list
        anchors.top: header.bottom
        anchors.bottom: footer.top
        width: parent.width
        clip: true
        model: entries
        delegate: Rectangle {
            width: list.width
            height: root.unit * 3
            color: touch.pressed ? "#375573" : "#162430"
            Text {
                anchors.verticalCenter: parent.verticalCenter
                x: root.unit
                width: parent.width - 2 * x
                text: fileIsDir ? fileName + "/" : fileName
                textFormat: Text.PlainText
                font.pixelSize: root.unit
                color: "white"
                elide: Text.ElideMiddle
            }
            MouseArea {
                id: touch
                anchors.fill: parent
                enabled: fileIsDir || !ipaInstaller.busy
                onClicked: {
                    if (fileIsDir) {
                        root.location = fileURL
                        root.browsing = false
                    } else if (!root.browsing && /\.ipa$/i.test(fileName)) {
                        ipaInstaller.installIpa(filePath)
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            visible: !entries.count
            color: "#c2d8eb"
            font.pixelSize: root.unit * 0.85
            text: root.browsing ? (root.zh ? "没有子文件夹" : "No subfolders")
                                : (root.zh ? "当前目录没有 IPA 文件" : "No IPA files here")
        }
    }
    Column {
        id: footer
        anchors.bottom: parent.bottom
        width: parent.width
        Text {
            x: root.unit
            width: parent.width - 2 * x
            font.pixelSize: root.unit * 0.8
            color: "white"
            text: ipaInstaller.status || (root.zh ? "点击文件安装未加密的 ARM64 IPA" : "Tap an unencrypted ARM64 IPA to install")
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
        }
        Rectangle {
            width: parent.width
            height: root.unit * 2.7
            color: back.pressed ? "#375573" : "#203346"
            Text {
                anchors.centerIn: parent
                text: root.zh ? "返回系统" : "Return to system"
                color: "#a9dcff"
                font.pixelSize: root.unit
            }
            MouseArea {
                id: back
                anchors.fill: parent
                onClicked: { root.browsing = false; homeOverlay.closeIpaPicker() }
            }
        }
    }
}
