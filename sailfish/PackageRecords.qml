// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.6
import Sailfish.Silica 1.0

Page {
    id: page
    property var records
    readonly property bool zh: Qt.locale().name.indexOf("zh") === 0
    function tr(en, cn) { return zh ? cn : en }
    function environment(key) {
        if (key === "rootless") return "Rootless"
        if (key === "roothide") return "RootHide"
        if (key === "legacy") return tr("Legacy environment", "旧版环境")
        if (key === "none") return tr("No record", "未发现记录")
        return tr("Cannot read record", "无法读取记录")
    }
    function status(stage) {
        switch (stage) {
        case "installed": return tr("Registered", "注册成功")
        case "restored": return tr("Previous version restored", "已恢复旧版")
        case "recovery": return tr("Recovery pending", "等待恢复")
        case "failed": return tr("Failed", "安装失败")
        case "checking": return tr("Checking", "校验中")
        case "registering": return tr("Registering", "注册中")
        case "moving": return tr("Installing", "安装中")
        case "restoring": return tr("Restoring", "恢复中")
        default: return tr("No confirmed result", "没有确认结果")
        }
    }
    allowedOrientations: Orientation.All
    SilicaListView {
        anchors.fill: parent
        model: page.records && page.records.receipts ? page.records.receipts : []
        header: Column {
            width: page.width
            PageHeader { title: page.tr("Package records", "软件包记录") }
            DetailItem {
                label: page.tr("Environment", "包环境")
                value: page.environment(page.records ? page.records.environment : "")
            }
            SectionHeader { text: page.tr("Recent IPA installations", "最近的 IPA 安装记录") }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2*x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: page.records && page.records.receipts && page.records.receipts.length ?
                    page.tr("Up to 50 receipts. An app may have been removed since installation.", "最多显示 50 条回执，应用可能已在安装后卸载。") :
                    page.tr("No IPA receipts", "暂无 IPA 安装回执")
            }
        }
        delegate: ListItem {
            width: page.width
            contentHeight: Math.max(Theme.itemSizeMedium, info.height + Theme.paddingLarge)
            Column {
                id: info
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.horizontalPageMargin
                width: parent.width - 2*x
                Label { width: parent.width; textFormat: Text.PlainText; text: modelData.name; elide: Text.ElideMiddle }
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: Theme.secondaryColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: modelData.date + "   ·   " + page.status(modelData.stage)
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
