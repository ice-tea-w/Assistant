import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import "components"

// 设备同步（2026-12-18 交互改版）
//
// 页面按用户任务分层：
//   1. 未配对：只显示一次二选一连接引导；
//   2. 已配对：状态卡 + 同步的文件夹 + 条件出现的冲突提示；
//   3. 发送文件：配对后的两端共用，主机侧可选接收设备；
//   4. 设置：账号 / 设备名 / 自动同步 / 收件箱 / 诊断全部收进右侧抽屉。
// SyncBridge 的动作语义保持兼容；额外提供 lastSync* / 对端可达地址等展示数据。
Rectangle {
    id: syncPage
    color: "transparent"

    property string selfText: ""
    property string pageMode: "sync"      // sync | send
    property string pairingRole: ""       // "" | host | join
    property bool settingsOpen: false
    property bool showAllAddresses: false
    property bool autoPairPending: false
    property int autoPairTries: 0
    property bool conflictsExpanded: false
    property string joinError: ""
    property bool startedListenerHere: false
    property int nowTick: 0

    readonly property bool isClient: sync.peerPaired
    readonly property bool isHost: !sync.peerPaired && sync.pairedDevices.length > 0
    readonly property bool isPaired: syncPage.isClient || syncPage.isHost

    readonly property bool lastSyncFailed: sync.lastSyncAt > 0 && !sync.lastSyncOk
    readonly property bool lastSyncSucceeded: sync.lastSyncAt > 0 && sync.lastSyncOk

    readonly property int reachableDeviceCount: {
        var n = 0
        for (var i = 0; i < sync.pairedDevices.length; ++i) {
            if (sync.pairedDevices[i].reachable)
                n++
        }
        return n
    }

    readonly property var reachableDevices: {
        var out = []
        for (var i = 0; i < sync.pairedDevices.length; ++i) {
            const dev = sync.pairedDevices[i]
            if (dev.reachable)
                out.push(dev)
        }
        return out
    }

    readonly property bool sendAvailable: syncPage.isClient
                                           || (syncPage.isHost
                                               && (syncPage.reachableDeviceCount > 0
                                                   || sync.outboxCount > 0))

    readonly property string autoSyncSummary: {
        if (sync.watchFiles && sync.intervalMinutes > 0)
            return "自动同步：已开启 · 每 " + sync.intervalMinutes + " 分钟检查"
        if (sync.watchFiles)
            return "自动同步：已开启 · 文件变化时"
        if (sync.intervalMinutes > 0)
            return "自动同步：已开启 · 每 " + sync.intervalMinutes + " 分钟检查"
        return "自动同步：已关闭"
    }

    readonly property int otherAccountDevices: {
        var n = 0
        if (account.loggedIn) {
            for (var i = 0; i < account.devices.length; ++i) {
                if (!account.devices[i].isSelf)
                    n++
            }
        }
        return n
    }

    readonly property color stateColor: {
        if (syncPage.isPaired && sync.roots.length === 0)
            return Style.warning
        if (sync.busy)
            return Style.warning
        if (syncPage.lastSyncFailed)
            return Style.danger
        if (syncPage.isClient)
            return syncPage.lastSyncSucceeded ? Style.success : Style.accent
        if (syncPage.isHost) {
            if (!sync.netRunning)
                return Style.warning
            return syncPage.reachableDeviceCount > 0 ? Style.success : Style.accent
        }
        return Style.text3
    }

    readonly property string stateTitle: {
        if (syncPage.isClient) {
            if (sync.roots.length === 0)
                return "先添加同步文件夹"
            if (sync.busy)
                return "正在同步…"
            if (syncPage.lastSyncFailed)
                return "同步未完成"
            if (syncPage.lastSyncSucceeded)
                return "已同步"
            return "已配对"
        }
        if (syncPage.isHost) {
            if (sync.roots.length === 0)
                return "先添加同步文件夹"
            if (sync.busy)
                return "正在同步…"
            if (syncPage.lastSyncFailed)
                return "同步未完成"
            if (syncPage.reachableDeviceCount > 0)
                return "已配对"
            if (sync.netRunning)
                return "等待对方连接一次"
            return "本机连接已关闭"
        }
        return ""
    }

    readonly property string stateDetail: {
        if (syncPage.isClient) {
            if (sync.roots.length === 0)
                return "添加一个文件夹后，就可以开始同步了。"
            if (sync.busy)
                return sync.statusText
            if (sync.lastSyncAt > 0)
                return (sync.lastSyncOk ? "上次同步 " : "上次尝试 ")
                        + syncPage.relativeTime(sync.lastSyncAt)
                        + " · " + sync.lastSyncSummary
            return "已与主机配对，点「立即同步」开始。"
        }
        if (syncPage.isHost) {
            if (sync.roots.length === 0)
                return "添加后，对方连过来才能看到内容。"
            if (sync.busy)
                return sync.statusText
            if (syncPage.lastSyncFailed && sync.lastSyncAt > 0)
                return "上次尝试 " + syncPage.relativeTime(sync.lastSyncAt)
                        + " · " + sync.lastSyncSummary
            if (syncPage.reachableDeviceCount > 0) {
                if (syncPage.reachableDeviceCount === 1
                        && sync.pairedDevices.length === 1) {
                    const name = sync.pairedDevices[0].name || ""
                    if (name.length > 0)
                        return "点「立即同步」会主动连回「" + name + "」，只传差异。"
                }
                const tail = sync.netRunning
                             ? "点「立即同步」会主动连回最近连过的设备，只传差异。"
                             : "可以主动同步；本机连接已关闭，对方暂时连不进来。"
                return "已授权 " + sync.pairedDevices.length + " 台设备。" + tail
            }
            if (sync.netRunning)
                return "等对方来连一次（让对方点「立即同步」），记下地址后这里也能主动同步。"
            return "开启本机连接，等对方来连一次后就能互相主动同步。"
        }
        return ""
    }

    // ---- 动作 ----

    function relativeTime(epoch) {
        syncPage.nowTick
        if (!epoch || epoch <= 0)
            return ""
        const diff = Math.max(0, Math.floor(Date.now() / 1000) - epoch)
        if (diff < 60)      return "刚刚"
        if (diff < 3600)    return Math.floor(diff / 60) + " 分钟前"
        if (diff < 86400)   return Math.floor(diff / 3600) + " 小时前"
        if (diff < 604800)  return Math.floor(diff / 86400) + " 天前"
        const d = new Date(epoch * 1000)
        const pad = function(n) { return n < 10 ? "0" + n : "" + n }
        return (d.getMonth() + 1) + "月" + d.getDate() + "日 "
                + pad(d.getHours()) + ":" + pad(d.getMinutes())
    }

    function beginHost() {
        syncPage.pairingRole = "host"
        syncPage.showAllAddresses = false
        if (sync.roots.length === 0) {
            syncPage.autoPairPending = false
            return
        }
        if (!sync.netRunning) {
            sync.startNetServer()
            syncPage.startedListenerHere = true
        }
        if (!sync.pairActive) {
            syncPage.autoPairPending = true
            syncPage.autoPairTries = 0
        }
    }

    function resetPairingChoice() {
        syncPage.autoPairPending = false
        syncPage.autoPairTries = 0
        if (sync.pairActive)
            sync.stopPairing()
        if (syncPage.startedListenerHere && sync.pairedDevices.length === 0)
            sync.stopNetServer()
        syncPage.startedListenerHere = false
        syncPage.showAllAddresses = false
        syncPage.pairingRole = ""
    }

    function chooseJoin() {
        syncPage.joinError = ""
        syncPage.pairingRole = "join"
    }

    function openSettings() {
        syncPage.settingsOpen = true
        settingsFlick.contentY = 0
    }

    function pairNow() {
        syncPage.joinError = ""
        sync.pairWithPeer(joinAddressField.text.trim(), joinCodeField.text.trim())
    }

    function askConfirm(action, heading, message, acceptText, target) {
        confirmDialog.confirmAction = action
        confirmDialog.confirmTitle = heading
        confirmDialog.confirmMessage = message
        confirmDialog.confirmAcceptText = acceptText
        confirmDialog.confirmTarget = target
        confirmDialog.open()
    }

    onSendAvailableChanged: {
        if (!syncPage.sendAvailable)
            syncPage.pageMode = "sync"
    }

    onIsPairedChanged: {
        if (!syncPage.isPaired) {
            syncPage.pageMode = "sync"
            syncPage.joinError = ""
        }
    }

    Component.onDestruction: {
        if (syncPage.startedListenerHere && sync.pairedDevices.length === 0)
            sync.stopNetServer()
    }

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: Style.pagePadding
        clip: true
        contentWidth: width
        contentHeight: contentColumn.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar { }

        ColumnLayout {
            id: contentColumn
            width: flick.width
            spacing: 12

            AppSectionHeader {
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                title: "设备同步"
                subtitle: "在两台电脑之间直接同步文件夹，文件不经过服务器"

                AppButton {
                    text: "设置"
                    icon: "settings"
                    variant: "ghost"
                    small: true
                    onClicked: syncPage.openSettings()
                }
            }

            // ---- 已配对后的页签 ----
            Rectangle {
                id: tabBar
                visible: syncPage.sendAvailable
                Layout.preferredWidth: 206
                Layout.preferredHeight: 34
                radius: Style.radiusControl
                color: Style.surface2
                border.width: 1
                border.color: Style.line

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 3
                    spacing: 2

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 6
                        color: syncPage.pageMode === "sync" ? Style.surface : "transparent"
                        border.width: syncPage.pageMode === "sync" ? 1 : 0
                        border.color: Style.line

                        Text {
                            anchors.centerIn: parent
                            text: "同步文件夹"
                            color: syncPage.pageMode === "sync" ? Style.accent : Style.text2
                            font.pixelSize: Style.fontLabel
                            font.weight: syncPage.pageMode === "sync" ? Font.DemiBold : Font.Normal
                            font.family: Style.fontFamily
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: syncPage.pageMode = "sync"
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 6
                        color: syncPage.pageMode === "send" ? Style.surface : "transparent"
                        border.width: syncPage.pageMode === "send" ? 1 : 0
                        border.color: Style.line

                        Text {
                            anchors.centerIn: parent
                            text: "发送文件"
                            color: syncPage.pageMode === "send" ? Style.accent : Style.text2
                            font.pixelSize: Style.fontLabel
                            font.weight: syncPage.pageMode === "send" ? Font.DemiBold : Font.Normal
                            font.family: Style.fontFamily
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: syncPage.pageMode = "send"
                        }
                    }
                }
            }

            // ---- 首次连接引导 ----
            AppCard {
                id: onboardingCard
                Layout.fillWidth: true
                visible: !syncPage.isPaired
                padding: 18

                ColumnLayout {
                    width: parent.width
                    spacing: 14

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Rectangle {
                            Layout.preferredWidth: 38
                            Layout.preferredHeight: 38
                            radius: 11
                            color: Style.accentSoft
                            border.width: 1
                            border.color: Style.accentBorder

                            AppIcon {
                                anchors.centerIn: parent
                                name: "link"
                                size: 18
                                iconColor: Style.accent
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Text {
                                Layout.fillWidth: true
                                text: syncPage.pairingRole === ""
                                      ? "把两台电脑连起来"
                                      : (syncPage.pairingRole === "host"
                                         ? "让另一台电脑连过来"
                                         : "连接另一台电脑")
                                color: Style.text
                                font.pixelSize: Style.fontSubtitle
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            Text {
                                Layout.fillWidth: true
                                text: syncPage.pairingRole === ""
                                      ? "文件只在你的设备之间传输，不经过服务器。"
                                      : (syncPage.pairingRole === "host"
                                         ? "这台电脑显示配对码，另一台电脑输入地址和配对码。"
                                         : "输入另一台电脑显示的地址和 6 位配对码。")
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }

                        AppButton {
                            visible: syncPage.pairingRole !== ""
                            text: "换一种方式"
                            variant: "ghost"
                            small: true
                            onClicked: syncPage.resetPairingChoice()
                        }
                    }

                    // 二选一
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        visible: syncPage.pairingRole === ""

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 106
                            radius: Style.radiusControl
                            color: hostChoiceMouse.containsMouse ? Style.surface2 : Style.surface
                            border.width: 1
                            border.color: hostChoiceMouse.containsMouse ? Style.accentBorder : Style.line
                            Behavior on color { ColorAnimation { duration: Style.motionFast } }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 5

                                RowLayout {
                                    spacing: 7
                                    AppIcon { name: "wifi"; size: 16; iconColor: Style.accent }
                                    Text {
                                        text: "让另一台电脑连过来"
                                        color: Style.text
                                        font.pixelSize: Style.fontBody
                                        font.weight: Font.DemiBold
                                        font.family: Style.fontFamily
                                    }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: "这台电脑显示配对码，保持本应用运行。"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                    wrapMode: Text.WordWrap
                                }

                                Item { Layout.fillHeight: true }

                                RowLayout {
                                    spacing: 4
                                    Text {
                                        text: "选择"
                                        color: Style.accent
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                    }
                                    AppIcon { name: "arrowRight"; size: 12; iconColor: Style.accent }
                                }
                            }

                            MouseArea {
                                id: hostChoiceMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: syncPage.beginHost()
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 106
                            radius: Style.radiusControl
                            color: joinChoiceMouse.containsMouse ? Style.surface2 : Style.surface
                            border.width: 1
                            border.color: joinChoiceMouse.containsMouse ? Style.accentBorder : Style.line
                            Behavior on color { ColorAnimation { duration: Style.motionFast } }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 5

                                RowLayout {
                                    spacing: 7
                                    AppIcon { name: "link"; size: 16; iconColor: Style.accent }
                                    Text {
                                        text: "连接另一台电脑"
                                        color: Style.text
                                        font.pixelSize: Style.fontBody
                                        font.weight: Font.DemiBold
                                        font.family: Style.fontFamily
                                    }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: "输入对方屏幕上显示的地址和 6 位配对码。"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                    wrapMode: Text.WordWrap
                                }

                                Item { Layout.fillHeight: true }

                                RowLayout {
                                    spacing: 4
                                    Text {
                                        text: "选择"
                                        color: Style.accent
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                    }
                                    AppIcon { name: "arrowRight"; size: 12; iconColor: Style.accent }
                                }
                            }

                            MouseArea {
                                id: joinChoiceMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: syncPage.chooseJoin()
                            }
                        }
                    }

                    // 主机：显示配对码
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        visible: syncPage.pairingRole === "host"

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            visible: sync.roots.length === 0

                            Text {
                                Layout.fillWidth: true
                                text: "开始连接前，先添加要同步的文件夹。"
                                color: Style.text2
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            AppButton {
                                text: "添加文件夹…"
                                icon: "plus"
                                variant: "primary"
                                small: true
                                onClicked: rootDialog.open()
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            visible: sync.roots.length > 0

                            Rectangle {
                                Layout.fillWidth: true
                                visible: sync.pairActive && sync.pairCode.length > 0
                                implicitHeight: codeColumn.implicitHeight + 28
                                radius: Style.radiusControl
                                color: Style.surface2
                                border.width: 1
                                border.color: Style.line

                                ColumnLayout {
                                    id: codeColumn
                                    anchors.fill: parent
                                    anchors.margins: 14
                                    spacing: 4

                                    Text {
                                        text: "配对码"
                                        color: Style.text3
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: sync.pairCode
                                        color: Style.accent
                                        font.pixelSize: 34
                                        font.weight: Font.DemiBold
                                        font.letterSpacing: 6
                                        font.family: "Consolas"
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        text: "5 分钟内有效 · 只能使用一次"
                                        color: Style.text3
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    Layout.fillWidth: true
                                    visible: syncPage.autoPairPending && !sync.pairActive
                                    text: "正在准备配对码…"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                }

                                AppButton {
                                    visible: !sync.netRunning
                                    text: "开始连接"
                                    icon: "link"
                                    variant: "primary"
                                    small: true
                                    onClicked: syncPage.beginHost()
                                }

                                AppButton {
                                    visible: sync.netRunning && !sync.pairActive
                                            && !syncPage.autoPairPending
                                    text: "显示配对码"
                                    variant: "primary"
                                    small: true
                                    onClicked: sync.startPairing()
                                }

                                AppButton {
                                    visible: sync.pairActive
                                    text: "换一个码"
                                    variant: "secondary"
                                    small: true
                                    onClicked: sync.startPairing()
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: sync.netRunning

                                Text {
                                    text: "本机地址"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: sync.netAddress.length > 0
                                          ? sync.netAddress : "正在获取地址…"
                                    color: Style.text
                                    font.pixelSize: Style.fontCaption
                                    font.family: "Consolas"
                                    elide: Text.ElideMiddle
                                }

                                AppIconButton {
                                    icon: "copy"
                                    iconSize: 12
                                    tooltip: "复制地址"
                                    enabled: sync.netAddress.length > 0
                                    onClicked: sync.copyToClipboard(sync.netAddress)
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: sync.pairActive
                                text: "在另一台电脑上选择「连接另一台电脑」，输入上面的地址和配对码。"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            AppButton {
                                visible: sync.netRunning && sync.netAddresses.length > 1
                                text: syncPage.showAllAddresses
                                      ? "收起其他地址" : "查看其他地址"
                                variant: "ghost"
                                small: true
                                onClicked: syncPage.showAllAddresses = !syncPage.showAllAddresses
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                visible: syncPage.showAllAddresses && sync.netRunning

                                Repeater {
                                    model: sync.netAddresses

                                    delegate: RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Text {
                                            text: modelData.name + " · " + modelData.kind
                                            color: Style.text3
                                            font.pixelSize: Style.fontMicro
                                            font.family: Style.fontFamily
                                            Layout.preferredWidth: 110
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            Layout.fillWidth: true
                                            text: modelData.address
                                            color: Style.text2
                                            font.pixelSize: Style.fontCaption
                                            font.family: "Consolas"
                                            elide: Text.ElideMiddle
                                        }

                                        AppIconButton {
                                            icon: "copy"
                                            iconSize: 11
                                            tooltip: "复制地址"
                                            onClicked: sync.copyToClipboard(modelData.address)
                                        }
                                    }
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: !sync.netRunning && sync.netStatus.length > 0
                                text: sync.netStatus
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    // 连接方：输入地址 + 6 位码
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        visible: syncPage.pairingRole === "join"

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Text {
                                text: "同账号设备"
                                color: Style.text2
                                font.pixelSize: Style.fontLabel
                                font.weight: Font.Medium
                                font.family: Style.fontFamily
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: account.loggedIn
                                text: account.email
                                color: Style.text3
                                font.pixelSize: Style.fontMicro
                                font.family: Style.fontFamily
                                elide: Text.ElideRight
                            }

                            Item { Layout.fillWidth: true; visible: !account.loggedIn }

                            AppButton {
                                visible: account.loggedIn
                                text: "刷新"
                                variant: "ghost"
                                small: true
                                onClicked: account.refreshDevices()
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: !account.loggedIn
                            text: "登录账号后，可以直接从同账号设备里选一台。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }

                        AppButton {
                            visible: !account.loggedIn
                            text: "登录账号查找设备"
                            icon: "link"
                            variant: "soft"
                            small: true
                            onClicked: syncPage.openSettings()
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: account.loggedIn && syncPage.otherAccountDevices === 0
                            text: "没有找到其他设备。让另一台电脑也登录同一账号并打开应用后再刷新。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 5
                            visible: account.loggedIn && syncPage.otherAccountDevices > 0

                            Repeater {
                                model: account.loggedIn ? account.devices : []

                                delegate: Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: 38
                                    visible: !modelData.isSelf
                                    radius: Style.radiusControl
                                    color: Style.surface2

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 6
                                        spacing: 8

                                        Text {
                                            Layout.fillWidth: true
                                            text: modelData.name || "未命名设备"
                                            color: Style.text
                                            font.pixelSize: Style.fontCaption
                                            font.family: Style.fontFamily
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            Layout.preferredWidth: 126
                                            horizontalAlignment: Text.AlignRight
                                            text: account.addressAt(index).length > 0
                                                  ? account.addressAt(index) : "—"
                                            color: Style.text3
                                            font.pixelSize: Style.fontMicro
                                            font.family: "Consolas"
                                            elide: Text.ElideMiddle
                                        }

                                        AppButton {
                                            text: "使用"
                                            variant: "soft"
                                            small: true
                                            enabled: account.addressAt(index).length > 0
                                            onClicked: {
                                                joinAddressField.text = account.addressAt(index)
                                                joinCodeField.forceActiveFocus()
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: "或手动输入地址"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            AppTextField {
                                id: joinAddressField
                                Layout.fillWidth: true
                                compact: true
                                clearable: true
                                placeholder: "主机地址，例如 192.168.1.8:45871"
                            }

                            AppTextField {
                                id: joinCodeField
                                Layout.preferredWidth: 92
                                compact: true
                                placeholder: "6 位码"
                                maximumLength: 6
                                inputMethodHints: Qt.ImhDigitsOnly
                                onAccepted: {
                                    if (joinAddressField.text.length > 0
                                            && joinCodeField.text.length === 6)
                                        syncPage.pairNow()
                                }
                            }

                            AppButton {
                                text: "配对"
                                variant: "primary"
                                small: true
                                enabled: joinAddressField.text.length > 0
                                         && joinCodeField.text.length === 6
                                onClicked: syncPage.pairNow()
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            text: "地址和 6 位配对码在另一台电脑的「让另一台电脑连过来」里。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: syncPage.joinError.length > 0
                            text: syncPage.joinError
                            color: Style.danger
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }

            // ---- 已配对后的状态 ----
            AppCard {
                Layout.fillWidth: true
                visible: syncPage.isPaired && syncPage.pageMode === "sync"

                ColumnLayout {
                    width: parent.width
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 5
                            Layout.preferredWidth: 8
                            Layout.preferredHeight: 8
                            radius: 4
                            color: syncPage.stateColor
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Text {
                                Layout.fillWidth: true
                                text: syncPage.stateTitle
                                color: Style.text
                                font.pixelSize: Style.fontSubtitle
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            Text {
                                Layout.fillWidth: true
                                text: syncPage.stateDetail
                                color: syncPage.lastSyncFailed ? Style.danger : Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }

                        AppButton {
                            visible: sync.roots.length > 0
                                     && (syncPage.isClient
                                         || (syncPage.isHost
                                             && syncPage.reachableDeviceCount > 0))
                            text: sync.busy ? "同步中…"
                                  : (syncPage.lastSyncFailed ? "重试" : "立即同步")
                            icon: "sync"
                            variant: "primary"
                            enabled: !sync.busy
                            onClicked: sync.syncNow()
                        }

                        AppButton {
                            visible: (syncPage.isClient || syncPage.isHost)
                                     && sync.roots.length === 0
                            text: "添加文件夹…"
                            icon: "plus"
                            variant: "primary"
                            small: true
                            onClicked: rootDialog.open()
                        }

                        AppButton {
                            visible: syncPage.isHost && sync.roots.length > 0
                                     && !sync.netRunning
                            text: "开启连接"
                            icon: "link"
                            variant: syncPage.reachableDeviceCount > 0
                                     ? "secondary" : "primary"
                            small: syncPage.reachableDeviceCount > 0
                            onClicked: sync.startNetServer()
                        }
                    }

                    ProgressBar {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 4
                        from: 0
                        to: 100
                        value: sync.progress
                        visible: sync.busy
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            Layout.fillWidth: true
                            text: syncPage.autoSyncSummary
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            elide: Text.ElideRight
                        }

                        Text {
                            visible: syncPage.isClient
                                     && sync.peerName.length > 0
                                     && sync.peerName !== "尚未同步"
                            text: "主机 " + sync.peerName
                            color: Style.text3
                            font.pixelSize: Style.fontMicro
                            font.family: Style.fontFamily
                            elide: Text.ElideMiddle
                            Layout.maximumWidth: 190
                        }

                        Text {
                            visible: syncPage.isHost && syncPage.reachableDeviceCount > 0
                            text: "可主动连接 " + syncPage.reachableDeviceCount + " 台"
                            color: Style.text3
                            font.pixelSize: Style.fontMicro
                            font.family: Style.fontFamily
                        }
                    }
                }
            }

            // ---- 同步的文件夹 ----
            AppCard {
                Layout.fillWidth: true
                visible: (syncPage.isPaired && syncPage.pageMode === "sync")
                         || (!syncPage.isPaired && syncPage.pairingRole === "host")

                ColumnLayout {
                    width: parent.width
                    spacing: 9

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: "同步的文件夹"
                            color: Style.text
                            font.pixelSize: Style.fontSubtitle
                            font.weight: Font.DemiBold
                            font.family: Style.fontFamily
                        }

                        Item { Layout.fillWidth: true }

                        AppButton {
                            text: "添加文件夹…"
                            icon: "plus"
                            variant: "secondary"
                            small: true
                            onClicked: rootDialog.open()
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: sync.roots.length === 0
                        text: "还没有要同步的文件夹。点「添加文件夹…」选一个；用行尾的「⋯」可以修改配对名称或移除。"
                        color: Style.text3
                        font.pixelSize: Style.fontCaption
                        font.family: Style.fontFamily
                        wrapMode: Text.WordWrap
                    }

                    Repeater {
                        model: sync.roots

                        delegate: Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 48
                            radius: Style.radiusControl
                            color: Style.surface2

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 4
                                spacing: 8

                                AppIcon {
                                    name: "folder"
                                    size: 15
                                    iconColor: Style.text3
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0

                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.alias.length > 0
                                              ? modelData.alias : "未命名文件夹"
                                        color: Style.text
                                        font.pixelSize: Style.fontBody
                                        font.weight: Font.Medium
                                        font.family: Style.fontFamily
                                        elide: Text.ElideRight
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.localPath
                                        color: Style.text3
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                        elide: Text.ElideMiddle
                                    }
                                }

                                AppIconButton {
                                    icon: "more"
                                    iconSize: 14
                                    tooltip: "更多操作"
                                    onClicked: rootMenu.popup()
                                }
                            }

                            Menu {
                                id: rootMenu

                                MenuItem {
                                    text: "修改配对名称…"
                                    onTriggered: {
                                        renameDialog.targetAlias = modelData.alias
                                        renameField.text = modelData.alias
                                        renameDialog.open()
                                    }
                                }

                                MenuSeparator { }

                                MenuItem {
                                    text: "移除文件夹"
                                    onTriggered: {
                                        syncPage.askConfirm(
                                            "removeRoot",
                                            "移除文件夹",
                                            "移除「" + modelData.alias + "」后，这台电脑不再同步它。"
                                                + "本机文件不会被删除。",
                                            "移除",
                                            modelData.alias)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ---- 冲突：有内容才出现 ----
            AppCard {
                Layout.fillWidth: true
                visible: syncPage.isPaired && syncPage.pageMode === "sync"
                         && sync.conflicts.length > 0
                danger: true

                ColumnLayout {
                    width: parent.width
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        AppIcon {
                            name: "alert"
                            size: 17
                            iconColor: Style.danger
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Text {
                                Layout.fillWidth: true
                                text: "同步冲突（" + sync.conflicts.length + "）"
                                color: Style.text
                                font.pixelSize: Style.fontSubtitle
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            Text {
                                Layout.fillWidth: true
                                text: "两边同时改了同一个文件，另一份已保留为冲突副本。"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }

                        AppButton {
                            text: syncPage.conflictsExpanded ? "收起" : "查看"
                            variant: "soft"
                            small: true
                            onClicked: syncPage.conflictsExpanded = !syncPage.conflictsExpanded
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        visible: syncPage.conflictsExpanded

                        Repeater {
                            model: sync.conflicts

                            delegate: Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: conflictColumn.implicitHeight + 16
                                radius: Style.radiusControl
                                color: Style.surface
                                border.width: 1
                                border.color: Style.line

                                ColumnLayout {
                                    id: conflictColumn
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    spacing: 3

                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.relPath
                                        color: Style.text
                                        font.pixelSize: Style.fontBody
                                        font.weight: Font.Medium
                                        font.family: Style.fontFamily
                                        wrapMode: Text.WordWrap
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: "保留副本：" + modelData.conflictCopy
                                        color: Style.text3
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                        wrapMode: Text.WordWrap
                                    }

                                    RowLayout {
                                        spacing: 10

                                        Text {
                                            text: modelData.detectedAt
                                            color: Style.text3
                                            font.pixelSize: Style.fontMicro
                                            font.family: Style.fontFamily
                                        }

                                        AppButton {
                                            text: "打开所在文件夹"
                                            variant: "ghost"
                                            small: true
                                            onClicked: sync.openConflictFolder(modelData.index)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ---- 发送文件（已配对的任一端） ----
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: syncPage.isPaired && syncPage.sendAvailable
                         && syncPage.pageMode === "send"

                AppCard {
                    id: sendCard
                    Layout.fillWidth: true

                    DropArea {
                        id: dropArea
                        anchors.fill: parent
                        onDropped: {
                            var files = []
                            for (var i = 0; i < drop.urls.length; ++i)
                                files.push(String(drop.urls[i]))
                            sync.queueSend(files)
                        }
                    }

                    ColumnLayout {
                        width: parent.width
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Text {
                                text: "发送文件"
                                color: Style.text
                                font.pixelSize: Style.fontSubtitle
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            Item { Layout.fillWidth: true }

                            Text {
                                text: dropArea.containsDrag ? "松手即发送"
                                                            : "直接发到对方收件箱"
                                color: dropArea.containsDrag ? Style.accent : Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                elide: Text.ElideRight
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            visible: syncPage.isHost && syncPage.reachableDeviceCount > 0

                            Text {
                                text: "发送到"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                            }

                            Flow {
                                Layout.fillWidth: true
                                spacing: 6

                                Repeater {
                                    model: syncPage.reachableDevices

                                    AppChip {
                                        text: modelData.name && modelData.name.length > 0
                                              ? modelData.name : modelData.deviceId
                                        selected: modelData.deviceId === sync.sendTargetDevice
                                        onClicked: sync.setSendTargetDevice(modelData.deviceId)
                                    }
                                }
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: syncPage.isHost && sync.outboxCount > 0
                            text: syncPage.reachableDeviceCount > 0
                                  ? "待发送队列清空后才能切换接收设备。"
                                  : "还没有连上来的接收设备：等对方连一次；队列里的旧条目仍可移除。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                        }

                        Text {
                            Layout.fillWidth: true
                            text: "发文件是一次性投递，不会改变同步的文件夹。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 94
                            radius: Style.radiusControl
                            color: dropArea.containsDrag ? Style.accentSoft : Style.surface2
                            border.width: 1
                            border.color: dropArea.containsDrag ? Style.accent : Style.lineStrong

                            ColumnLayout {
                                anchors.centerIn: parent
                                spacing: 4

                                AppIcon {
                                    Layout.alignment: Qt.AlignHCenter
                                    name: "send"
                                    size: 19
                                    iconColor: dropArea.containsDrag ? Style.accent : Style.text3
                                }

                                Text {
                                    Layout.alignment: Qt.AlignHCenter
                                    text: "把文件拖到这里"
                                    color: Style.text2
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                }

                                Text {
                                    Layout.alignment: Qt.AlignHCenter
                                    text: "或点下面的「选择文件」"
                                    color: Style.text3
                                    font.pixelSize: Style.fontMicro
                                    font.family: Style.fontFamily
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            AppButton {
                                text: "选择文件…"
                                icon: "plus"
                                variant: "secondary"
                                small: true
                                onClicked: sendDialog.open()
                            }

                            AppButton {
                                text: sync.outboxCount > 0
                                      ? "立即发送（" + sync.outboxCount + "）"
                                      : "立即发送"
                                icon: "send"
                                variant: "primary"
                                small: true
                                enabled: sync.outboxCount > 0 && !sync.sending
                                onClicked: sync.sendQueuedNow()
                            }

                            Item { Layout.fillWidth: true }
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: sync.outboxCount === 0
                            text: "队列是空的。拖文件到这张卡片上，或点「选择文件…」。"
                            color: Style.text3
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            wrapMode: Text.WordWrap
                        }

                        Repeater {
                            model: sync.outboxList

                            delegate: Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: 38
                                radius: 6
                                color: Style.surface2

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 4
                                    spacing: 8

                                    AppIcon {
                                        name: "file"
                                        size: 14
                                        iconColor: Style.text3
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.name
                                        color: Style.text
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                        elide: Text.ElideMiddle
                                    }

                                    Text {
                                        Layout.preferredWidth: 190
                                        horizontalAlignment: Text.AlignRight
                                        text: modelData.lastError.length > 0
                                              ? "重试 " + modelData.attempts + " 次：" + modelData.lastError
                                              : (modelData.attempts > 0
                                                 ? "已重试 " + modelData.attempts + " 次"
                                                 : Math.round(modelData.size / 1024) + " KB")
                                        color: modelData.lastError.length > 0 ? Style.danger : Style.text3
                                        font.pixelSize: Style.fontMicro
                                        font.family: Style.fontFamily
                                        elide: Text.ElideRight
                                    }

                                    AppIconButton {
                                        icon: "close"
                                        iconSize: 11
                                        tooltip: "移除"
                                        onClicked: sync.removeQueuedItem(modelData.id)
                                    }
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            ProgressBar {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 4
                                indeterminate: true
                                visible: sync.sending
                            }

                            Text {
                                Layout.fillWidth: true
                                text: String(sync.sendStatus)
                                visible: sync.sendStatus.length > 0 && !sync.sending
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                elide: Text.ElideRight
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            AppIcon {
                                name: "inbox"
                                size: 15
                                iconColor: Style.text3
                            }

                            Text {
                                Layout.fillWidth: true
                                text: "收到的文件在 " + sync.inboxDir
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                elide: Text.ElideMiddle
                            }

                            AppButton {
                                text: "打开收件箱"
                                variant: "ghost"
                                small: true
                                onClicked: sync.openInbox()
                            }
                        }
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                text: "Assistant v" + appVersion + " · 设备同步"
                color: Style.text3
                font.pixelSize: Style.fontCaption
                font.family: Style.fontFamily
            }
        }
    }

    // ---- 设置抽屉 ----
    Item {
        id: settingsOverlay
        anchors.fill: parent
        visible: syncPage.settingsOpen
        z: 200

        Rectangle {
            anchors.fill: parent
            color: "#80000000"

            MouseArea {
                anchors.fill: parent
                onClicked: syncPage.settingsOpen = false
            }
        }

        Rectangle {
            id: settingsSheet
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Math.min(460, parent.width)
            color: Style.surface
            border.width: 1
            border.color: Style.lineStrong

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Text {
                        text: "同步设置"
                        color: Style.text
                        font.pixelSize: Style.fontTitle
                        font.weight: Font.DemiBold
                        font.family: Style.fontFamily
                    }

                    Item { Layout.fillWidth: true }

                    AppIconButton {
                        icon: "close"
                        iconSize: 14
                        tooltip: "关闭"
                        onClicked: syncPage.settingsOpen = false
                    }
                }

                Flickable {
                    id: settingsFlick
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: width
                    contentHeight: settingsColumn.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: AppScrollBar { }

                    ColumnLayout {
                        id: settingsColumn
                        width: settingsFlick.width
                        spacing: 14

                        AccountCard {
                            Layout.fillWidth: true
                            onAddressPicked: function(address) {
                                if (syncPage.isPaired) {
                                    toast.show("这台电脑已经配对；要重新配对，先解除当前配对", "info")
                                    return
                                }
                                joinAddressField.text = address
                                syncPage.pairingRole = "join"
                                syncPage.pageMode = "sync"
                                syncPage.settingsOpen = false
                                toast.show("已填入地址", "info")
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: Style.line
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 7

                            Text {
                                text: "这台电脑"
                                color: Style.text
                                font.pixelSize: Style.fontLabel
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                AppTextField {
                                    id: deviceField
                                    Layout.fillWidth: true
                                    compact: true
                                    text: sync.deviceName
                                    placeholder: "这台电脑的名字"
                                }

                                AppButton {
                                    text: "保存"
                                    variant: "primary"
                                    small: true
                                    enabled: deviceField.text.trim().length > 0
                                    onClicked: sync.setDeviceName(deviceField.text)
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: "配对时，对方看到的就是这个名字。"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: Style.line
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 7

                            Text {
                                text: "自动同步"
                                color: Style.text
                                font.pixelSize: Style.fontLabel
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10

                                AppSwitch {
                                    checked: sync.watchFiles
                                    onToggled: sync.setWatchFiles(checked)
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1

                                    Text {
                                        text: "文件变化时自动同步"
                                        color: Style.text2
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: "本机文件改动后，自动发起一轮同步。"
                                        color: Style.text3
                                        font.pixelSize: Style.fontMicro
                                        font.family: Style.fontFamily
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    text: "定时检查"
                                    color: Style.text2
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                }

                                AppComboBox {
                                    id: intervalBox
                                    Layout.preferredWidth: 124
                                    model: ["关闭", "5 分钟", "15 分钟", "60 分钟"]

                                    Component.onCompleted: {
                                        const mins = sync.intervalMinutes
                                        if (mins === 5)        currentIndex = 1
                                        else if (mins === 15)  currentIndex = 2
                                        else if (mins === 60)  currentIndex = 3
                                        else                   currentIndex = 0
                                    }

                                    onActivated: {
                                        const table = [0, 5, 15, 60]
                                        sync.setAutoSyncInterval(table[currentIndex])
                                    }
                                }

                                Item { Layout.fillWidth: true }
                            }

                            Text {
                                Layout.fillWidth: true
                                text: "关闭后仍然可以随时点「立即同步」。"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: Style.line
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 7

                            Text {
                                text: "收件箱"
                                color: Style.text
                                font.pixelSize: Style.fontLabel
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            Text {
                                Layout.fillWidth: true
                                text: sync.inboxDir
                                color: Style.text2
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                elide: Text.ElideMiddle
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                AppButton {
                                    text: "更换…"
                                    variant: "secondary"
                                    small: true
                                    onClicked: inboxDialog.open()
                                }

                                AppButton {
                                    text: "恢复默认"
                                    variant: "ghost"
                                    small: true
                                    onClicked: sync.resetInboxDir()
                                }

                                Item { Layout.fillWidth: true }

                                AppButton {
                                    text: "打开"
                                    icon: "folder"
                                    variant: "ghost"
                                    small: true
                                    onClicked: sync.openInbox()
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: Style.line
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 7

                            Text {
                                text: "连接与诊断"
                                color: Style.text
                                font.pixelSize: Style.fontLabel
                                font.weight: Font.DemiBold
                                font.family: Style.fontFamily
                            }

                            Text {
                                Layout.fillWidth: true
                                text: sync.pairStatus
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: sync.netStatus.length > 0
                                text: sync.netStatus
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: sync.lastSyncAt > 0
                                text: (sync.lastSyncOk ? "上次同步：" : "上次尝试：")
                                      + syncPage.relativeTime(sync.lastSyncAt)
                                      + " · " + sync.lastSyncSummary
                                color: syncPage.lastSyncFailed ? Style.danger : Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: syncPage.isHost && sync.pairedDevices.length > 0
                                text: "已授权设备"
                                color: Style.text2
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                            }

                            Repeater {
                                model: sync.pairedDevices

                                delegate: RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    visible: syncPage.isHost

                                    Text {
                                        Layout.fillWidth: true
                                        color: Style.text2
                                        font.pixelSize: Style.fontCaption
                                        font.family: Style.fontFamily
                                        elide: Text.ElideMiddle
                                        text: (modelData.name.length > 0
                                               ? modelData.name : modelData.deviceId)
                                              + " · "
                                              + String(modelData.fingerprint).substring(0, 8)
                                    }

                                    AppButton {
                                        text: "解除"
                                        variant: "ghost"
                                        small: true
                                        onClicked: {
                                            const who = modelData.name.length > 0
                                                        ? modelData.name : modelData.deviceId
                                            syncPage.askConfirm(
                                                "forgetDevice",
                                                "解除设备",
                                                "解除后，「" + who + "」需要重新配对才能同步。",
                                                "解除",
                                                modelData.deviceId)
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: syncPage.isClient

                                Text {
                                    Layout.fillWidth: true
                                    text: "解除后需要重新输入地址和配对码。"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                    wrapMode: Text.WordWrap
                                }

                                AppButton {
                                    text: "解除配对"
                                    variant: "ghost"
                                    small: true
                                    onClicked: {
                                        syncPage.askConfirm(
                                            "unpair",
                                            "解除配对",
                                            "解除后，这台电脑需要重新配对才能继续同步。"
                                                + "同步文件夹里的文件不会被删除。",
                                            "解除配对",
                                            "")
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                visible: syncPage.isPaired

                                AppButton {
                                    text: sync.netRunning ? "停止本机连接" : "开启本机连接"
                                    variant: sync.netRunning ? "secondary" : "primary"
                                    small: true
                                    onClicked: {
                                        if (sync.netRunning)
                                            sync.stopNetServer()
                                        else
                                            sync.startNetServer()
                                    }
                                }

                                AppButton {
                                    text: sync.pairActive ? "换一个配对码" : "显示配对码"
                                    variant: "secondary"
                                    small: true
                                    visible: syncPage.isHost
                                    enabled: sync.netRunning
                                    onClicked: sync.startPairing()
                                }

                                AppButton {
                                    text: "放行防火墙"
                                    variant: "secondary"
                                    small: true
                                    onClicked: sync.openFirewallPort()
                                }
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: syncPage.isClient
                                text: sync.netRunning
                                      ? "本机也在监听，主机可以反连过来主动同步。"
                                      : "本机连接已关闭，主机暂时不能反连；你仍可主动同步。"
                                color: Style.text3
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                wrapMode: Text.WordWrap
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: syncPage.isHost && sync.pairActive

                                Text {
                                    text: "配对码"
                                    color: Style.text3
                                    font.pixelSize: Style.fontCaption
                                    font.family: Style.fontFamily
                                }

                                Text {
                                    text: sync.pairCode
                                    color: Style.accent
                                    font.pixelSize: 22
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 3
                                    font.family: "Consolas"
                                }

                                Item { Layout.fillWidth: true }

                                AppButton {
                                    text: "关闭配对码"
                                    variant: "ghost"
                                    small: true
                                    onClicked: sync.stopPairing()
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4
                                visible: syncPage.isHost && sync.netRunning

                                Repeater {
                                    model: sync.netAddresses

                                    delegate: RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Text {
                                            Layout.preferredWidth: 96
                                            text: modelData.name
                                            color: Style.text3
                                            font.pixelSize: Style.fontMicro
                                            font.family: Style.fontFamily
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            Layout.fillWidth: true
                                            text: modelData.address
                                            color: Style.text2
                                            font.pixelSize: Style.fontCaption
                                            font.family: "Consolas"
                                            elide: Text.ElideMiddle
                                        }

                                        AppIconButton {
                                            icon: "copy"
                                            iconSize: 11
                                            tooltip: "复制地址"
                                            onClicked: sync.copyToClipboard(modelData.address)
                                        }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                AppButton {
                                    text: "自检"
                                    icon: "shield"
                                    variant: "secondary"
                                    small: true
                                    onClicked: syncPage.selfText = sync.selfCheck()
                                }

                                Item { Layout.fillWidth: true }
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: syncPage.selfText.length > 0
                                text: syncPage.selfText
                                color: Style.text2
                                font.pixelSize: Style.fontCaption
                                font.family: Style.fontFamily
                                lineHeight: 1.35
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }
        }
    }

    // ---- 确认 / 改名 ----
    Dialog {
        id: confirmDialog
        title: confirmTitle
        modal: true
        width: 380
        anchors.centerIn: Overlay.overlay

        property string confirmAction: ""
        property string confirmTitle: ""
        property string confirmMessage: ""
        property string confirmTarget: ""
        property string confirmAcceptText: "确定"

        contentItem: Text {
            text: confirmDialog.confirmMessage
            width: confirmDialog.availableWidth
            color: Style.text
            font.pixelSize: Style.fontBody
            font.family: Style.fontFamily
            wrapMode: Text.WordWrap
        }

        footer: DialogButtonBox {
            Button {
                text: "取消"
                onClicked: confirmDialog.close()
            }
            Button {
                text: confirmDialog.confirmAcceptText
                onClicked: {
                    if (confirmDialog.confirmAction === "removeRoot")
                        sync.removeRoot(confirmDialog.confirmTarget)
                    else if (confirmDialog.confirmAction === "unpair")
                        sync.unpairPeer()
                    else if (confirmDialog.confirmAction === "forgetDevice")
                        sync.forgetDevice(confirmDialog.confirmTarget)
                    confirmDialog.close()
                }
            }
        }
    }

    Dialog {
        id: renameDialog
        title: "修改配对名称"
        modal: true
        width: 360
        anchors.centerIn: Overlay.overlay
        property string targetAlias: ""
        onOpened: renameField.text = targetAlias

        contentItem: ColumnLayout {
            width: renameDialog.availableWidth
            spacing: 8

            Text {
                Layout.fillWidth: true
                text: "两台电脑使用同一个配对名称，才会对应到同一个文件夹。"
                color: Style.text3
                font.pixelSize: Style.fontCaption
                font.family: Style.fontFamily
                wrapMode: Text.WordWrap
            }

            AppTextField {
                id: renameField
                Layout.fillWidth: true
                compact: true
                placeholder: "配对名称"
            }
        }

        footer: DialogButtonBox {
            Button {
                text: "取消"
                onClicked: renameDialog.close()
            }
            Button {
                text: "保存"
                enabled: renameField.text.trim().length > 0
                onClicked: {
                    sync.setRootAlias(renameDialog.targetAlias, renameField.text)
                    renameDialog.close()
                }
            }
        }
    }

    // ---- 选择器 / 轻提示 ----
    FolderDialog {
        id: rootDialog
        title: "选择要同步的文件夹"
        onAccepted: sync.addRoot(selectedFolder)
    }

    FolderDialog {
        id: inboxDialog
        title: "选择收件箱文件夹"
        onAccepted: sync.setInboxDir(selectedFolder)
    }

    FileDialog {
        id: sendDialog
        title: "选择要发送的文件"
        fileMode: FileDialog.OpenFiles
        onAccepted: sync.queueSend(selectedFiles)
    }

    AppToast { id: toast }

    Connections {
        target: sync

        function onPairingFinished(ok, message) {
            if (ok) {
                syncPage.joinError = ""
                toast.show(message, "success")
            } else {
                syncPage.joinError = message
                toast.show(message, "danger")
            }
        }

        function onDeliveryFinished(sent, failed) {
            if (failed > 0)
                toast.show("有 " + failed + " 个文件发送失败", "danger")
        }

        function onFilesReceived(count, inboxDir) {
            toast.show("收到 " + count + " 个文件", "success")
        }
    }

    // 设置里换了收件箱后，发送页签的路径会自动更新；
    // 这里只做原有配对状态的轮询刷新。
    Timer {
        interval: 3000
        running: true
        repeat: true
        onTriggered: sync.refreshPairState()
    }

    Timer {
        interval: 60000
        running: true
        repeat: true
        onTriggered: syncPage.nowTick++
    }

    // 服务端线程起来之前 startPairing 会失败，所以重试几次；成功后自动停。
    Timer {
        id: autoPairTimer
        interval: 250
        repeat: true
        running: syncPage.autoPairPending
        onTriggered: {
            if (sync.pairActive) {
                syncPage.autoPairPending = false
                return
            }
            if (!sync.netRunning || syncPage.autoPairTries >= 24) {
                syncPage.autoPairPending = false
                return
            }
            syncPage.autoPairTries += 1
            sync.startPairing()
        }
    }

}
