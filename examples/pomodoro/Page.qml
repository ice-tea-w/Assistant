// 番茄钟页面：自带 Timer，演示「可回收生命周期」——
// 页面销毁/插件停用时 onDispose 里的回调会把计时器停掉，
// 宿主看不见这个 Timer，只有插件自己知道要清。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root

    readonly property bool dark: host.isDark
    readonly property color fg:      dark ? "#e0e0e0" : "#1a1a1a"
    readonly property color muted:   dark ? "#666666" : "#999999"
    readonly property color bgColor: dark ? "#2c2c2c" : "#f0f0f0"
    readonly property color panel:   dark ? "#1e1e1e" : "#ffffff"
    readonly property color edge:    dark ? "#3d3d3d" : "#d0d0d0"
    readonly property color accent:  dark ? "#c45c4a" : "#d4604c"

    property int  workMinutes: 25
    property int  remainingSec: 25 * 60
    property bool running: false

    readonly property int totalSec: workMinutes * 60
    readonly property real progress:
        totalSec > 0 ? 1.0 - (remainingSec / totalSec) : 0

    function clockText(sec) {
        var m = Math.floor(sec / 60)
        var s = sec % 60
        return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s
    }

    function start() {
        if (remainingSec <= 0)
            remainingSec = totalSec
        running = true
        timer.start()
    }

    function pause() {
        running = false
        timer.stop()
    }

    function reset() {
        running = false
        timer.stop()
        remainingSec = totalSec
    }

    function finish() {
        running = false
        timer.stop()
        remainingSec = 0
        var notify = host.service("notify")
        if (notify)
            notify.show("番茄钟结束，休息一下吧")
        else
            host.toast("番茄钟结束")
    }

    Timer {
        id: timer
        interval: 1000
        repeat: true
        running: false
        onTriggered: {
            if (root.remainingSec > 0) {
                root.remainingSec -= 1
                if (root.remainingSec === 0)
                    root.finish()
            }
        }
    }

    Component.onCompleted: {
        workMinutes = host.setting("workMinutes", 25)
        remainingSec = workMinutes * 60

        // 生命周期：宿主在卸载本插件前会按逆序回收所有登记，包括这一条。
        host.onDispose(function () {
            timer.stop()
            host.log("info", "番茄钟清理：计时器已停止")
        })
    }

    color: bgColor

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: "番茄钟"
                color: root.fg
                font.pixelSize: 18
                font.bold: true
            }
            Text {
                text: root.running ? "专注中" : "已暂停"
                color: root.running ? root.accent : root.muted
                font.pixelSize: 11
            }
        }

        Item { Layout.fillHeight: true }

        // ---- 倒计时 ----
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: root.clockText(root.remainingSec)
            color: root.fg
            font.pixelSize: 56
            font.family: "Consolas"
            font.bold: true
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 8
            radius: 4
            color: root.panel
            border.width: 1
            border.color: root.edge

            Rectangle {
                width: parent.width * Math.max(0, Math.min(1, root.progress))
                height: parent.height
                radius: 4
                color: root.accent
                Behavior on width { NumberAnimation { duration: 200 } }
            }
        }

        Item { Layout.fillHeight: true }

        // ---- 控制 ----
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 10

            Repeater {
                model: [
                    { "label": "开始", "action": "start" },
                    { "label": "暂停", "action": "pause" },
                    { "label": "重置", "action": "reset" }
                ]

                Rectangle {
                    width: 88
                    height: 34
                    radius: 6
                    color: btnMouse.containsMouse ? root.accent : root.panel
                    border.width: 1
                    border.color: root.edge

                    Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: btnMouse.containsMouse ? "#ffffff" : root.fg
                        font.pixelSize: 13
                    }

                    MouseArea {
                        id: btnMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (modelData.action === "start") root.start()
                            else if (modelData.action === "pause") root.pause()
                            else root.reset()
                        }
                    }
                }
            }
        }

        // ---- 时长 ----
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 8

            Text {
                text: "专注时长"
                color: root.muted
                font.pixelSize: 11
            }

            ComboBox {
                Layout.preferredWidth: 90
                model: [15, 25, 45, 60]
                currentIndex: {
                    var list = [15, 25, 45, 60]
                    var i = list.indexOf(root.workMinutes)
                    return i < 0 ? 1 : i
                }
                enabled: !root.running
                onActivated: {
                    root.workMinutes = model[index]
                    host.setSetting("workMinutes", root.workMinutes)
                    root.reset()
                }
            }

            Text {
                text: "分钟"
                color: root.muted
                font.pixelSize: 11
            }
        }

        Text {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            horizontalAlignment: Text.AlignHCenter
            text: "计时器由插件自己创建；插件停用时 onDispose 会把它停掉。"
            color: root.muted
            font.pixelSize: 10
        }
    }
}
