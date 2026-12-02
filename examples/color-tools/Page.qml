// 颜色工具页面：HEX ↔ RGB，纯本地。
// 演示三件事：宿主配色（host.isDark）、服务注入（clipboard）、设置持久化（host.setting）。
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
    readonly property color accent:  dark ? "#3a6ea5" : "#4a90d9"

    // ---- 当前颜色 ----
    property int r: 58
    property int g: 110
    property int b: 165

    readonly property color swatch: Qt.rgba(r / 255, g / 255, b / 255, 1)
    readonly property string hex:
        "#" + pad(r.toString(16)) + pad(g.toString(16)) + pad(b.toString(16))

    function pad(s) { return s.length < 2 ? "0" + s : s.toUpperCase() }

    function fromHex(text) {
        var t = text.trim().replace("#", "")
        if (t.length === 3) {
            t = t[0] + t[0] + t[1] + t[1] + t[2] + t[2]
        }
        if (!/^[0-9a-fA-F]{6}$/.test(t))
            return false
        r = parseInt(t.substring(0, 2), 16)
        g = parseInt(t.substring(2, 4), 16)
        b = parseInt(t.substring(4, 6), 16)
        return true
    }

    function fromRgb(text) {
        var parts = text.split(/[,\s]+/).filter(function (p) { return p !== "" })
        if (parts.length < 3)
            return false
        var rr = parseInt(parts[0]), gg = parseInt(parts[1]), bb = parseInt(parts[2])
        if (isNaN(rr) || isNaN(gg) || isNaN(bb))
            return false
        r = Math.max(0, Math.min(255, rr))
        g = Math.max(0, Math.min(255, gg))
        b = Math.max(0, Math.min(255, bb))
        return true
    }

    // 页面一建出来就恢复上次颜色；变化时写回设置（颜色变化不频繁，不做防抖）
    Component.onCompleted: {
        var saved = host.setting("lastHex", "")
        if (!saved || !fromHex(saved))
            fromHex(hex)
        ready = true
    }

    color: bgColor

    onRChanged: persist()
    onGChanged: persist()
    onBChanged: persist()

    property bool ready: false
    function persist() {
        if (!ready)
            return
        host.setSetting("lastHex", hex)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                Layout.fillWidth: true
                text: "颜色工具"
                color: root.fg
                font.pixelSize: 18
                font.bold: true
            }

            Text {
                text: host.version
                color: root.muted
                font.pixelSize: 11
            }
        }

        // ---- 取色块 + HEX ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Rectangle {
                Layout.preferredWidth: 96
                Layout.preferredHeight: 96
                radius: 8
                color: root.swatch
                border.width: 1
                border.color: root.edge
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6

                Text {
                    text: "HEX（回车生效，支持 #abc / #aabbcc）"
                    color: root.muted
                    font.pixelSize: 11
                }

                TextField {
                    id: hexInput
                    Layout.fillWidth: true
                    text: root.hex
                    color: root.fg
                    font.pixelSize: 16
                    font.family: "Consolas"
                    selectByMouse: true
                    onAccepted: {
                        if (!root.fromHex(text))
                            host.toast("不是有效的 HEX 颜色")
                    }
                    // 值变化时同步显示（避免和滑块互相打架：只在非焦点时跟随）
                    Connections {
                        target: root
                        ignoreUnknownSignals: true
                        function onHexChanged() {
                            if (!hexInput.activeFocus)
                                hexInput.text = root.hex
                        }
                    }
                    background: Rectangle {
                        color: root.panel
                        radius: 6
                        border.color: hexInput.activeFocus ? root.accent : root.edge
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 30
                        radius: 6
                        color: copyMouse.containsMouse ? root.accent : root.panel
                        border.width: 1
                        border.color: root.edge

                        Text {
                            anchors.centerIn: parent
                            text: "复制 HEX"
                            color: copyMouse.containsMouse ? "#ffffff" : root.fg
                            font.pixelSize: 12
                        }

                        MouseArea {
                            id: copyMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                var clip = host.service("clipboard")
                                if (clip && clip.write(root.hex))
                                    host.toast("已复制 " + root.hex)
                                else
                                    host.toast("剪贴板不可用（缺 clipboard.write 权限？）")
                            }
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 72
                        Layout.preferredHeight: 30
                        radius: 6
                        color: "transparent"
                        border.width: 1
                        border.color: root.edge

                        Text {
                            anchors.centerIn: parent
                            text: "随机"
                            color: root.fg
                            font.pixelSize: 12
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                root.r = Math.floor(Math.random() * 256)
                                root.g = Math.floor(Math.random() * 256)
                                root.b = Math.floor(Math.random() * 256)
                            }
                        }
                    }
                }
            }
        }

        // ---- 滑块 ----
        Repeater {
            model: [
                { "label": "R", "value": root.r, "channel": 0 },
                { "label": "G", "value": root.g, "channel": 1 },
                { "label": "B", "value": root.b, "channel": 2 }
            ]

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    Layout.preferredWidth: 16
                    text: modelData.label
                    color: root.muted
                    font.pixelSize: 12
                }

                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: 255
                    stepSize: 1
                    value: modelData.value
                    onMoved: {
                        if (modelData.channel === 0) root.r = Math.round(value)
                        else if (modelData.channel === 1) root.g = Math.round(value)
                        else root.b = Math.round(value)
                    }
                }

                Text {
                    Layout.preferredWidth: 34
                    horizontalAlignment: Text.AlignRight
                    text: modelData.value
                    color: root.fg
                    font.pixelSize: 12
                    font.family: "Consolas"
                }
            }
        }

        // ---- RGB 输入 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text {
                text: "RGB"
                color: root.muted
                font.pixelSize: 11
            }

            TextField {
                id: rgbInput
                Layout.fillWidth: true
                placeholderText: "58, 110, 165"
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onAccepted: {
                    if (!root.fromRgb(text))
                        host.toast("请输入 R,G,B（0–255）")
                }
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: rgbInput.activeFocus ? root.accent : root.edge
                }
            }
        }

        Item { Layout.fillHeight: true }

        Text {
            Layout.fillWidth: true
            text: "上次颜色会记住（host.setting）；复制走 clipboard 服务，需要清单声明 clipboard.write。"
            color: root.muted
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }
    }
}
