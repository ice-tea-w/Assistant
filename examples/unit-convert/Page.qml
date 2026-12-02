// 单位换算页面：长度 / 重量 / 温度 / 数据量。纯本地，不联网。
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

    // ---- 单位表（factor 相对基准单位；温度单独处理）----
    readonly property var kinds: ({
        "长度": [
            { "name": "米",   "factor": 1 },
            { "name": "千米", "factor": 1000 },
            { "name": "厘米", "factor": 0.01 },
            { "name": "毫米", "factor": 0.001 },
            { "name": "英寸", "factor": 0.0254 },
            { "name": "英尺", "factor": 0.3048 },
            { "name": "英里", "factor": 1609.344 }
        ],
        "重量": [
            { "name": "克",   "factor": 1 },
            { "name": "千克", "factor": 1000 },
            { "name": "吨",   "factor": 1000000 },
            { "name": "磅",   "factor": 453.59237 },
            { "name": "盎司", "factor": 28.349523125 }
        ],
        "温度": [
            { "name": "摄氏度", "factor": 0 },
            { "name": "华氏度", "factor": 0 },
            { "name": "开尔文", "factor": 0 }
        ],
        "数据量": [
            { "name": "B",  "factor": 1 },
            { "name": "KB", "factor": 1024 },
            { "name": "MB", "factor": 1048576 },
            { "name": "GB", "factor": 1073741824 },
            { "name": "TB", "factor": 1099511627776 }
        ]
    })

    property string kind: host.setting("kind", "长度")
    property int fromIndex: host.setting("fromIndex", 0)
    property int toIndex:   host.setting("toIndex", 1)
    property string inputText: host.setting("inputText", "1")

    readonly property var units: kinds[kind] || []

    function unitName(i) {
        return units[i] ? units[i].name : ""
    }

    function convert() {
        var value = parseFloat(inputText)
        if (isNaN(value))
            return "—"

        if (kind === "温度")
            return convertTemperature(value)

        var from = units[fromIndex]
        var to = units[toIndex]
        if (!from || !to)
            return "—"

        var base = value * from.factor
        var result = base / to.factor
        return format(result)
    }

    function convertTemperature(value) {
        var from = unitName(fromIndex)
        var to = unitName(toIndex)

        // 先转成摄氏度
        var c = value
        if (from === "华氏度") c = (value - 32) * 5 / 9
        else if (from === "开尔文") c = value - 273.15

        if (to === "华氏度") return format(c * 9 / 5 + 32)
        if (to === "开尔文") return format(c + 273.15)
        return format(c)
    }

    function format(v) {
        if (!isFinite(v))
            return "—"
        var abs = Math.abs(v)
        if (abs !== 0 && (abs >= 1e12 || abs < 1e-6))
            return v.toExponential(6)
        // 最多 6 位有效小数，去掉尾随 0
        var s = v.toFixed(6)
        s = s.replace(/0+$/, "").replace(/\.$/, "")
        return s
    }

    function remember() {
        host.setSetting("kind", kind)
        host.setSetting("fromIndex", fromIndex)
        host.setSetting("toIndex", toIndex)
        host.setSetting("inputText", inputText)
    }

    color: bgColor

    // 显式同步下拉框：用户操作会打断 currentIndex 绑定，所以这里监听状态变化回填。
    Connections {
        target: root
        function onFromIndexChanged() { fromCombo.currentIndex = root.fromIndex }
        function onToIndexChanged()   { toCombo.currentIndex = root.toIndex }
        function onKindChanged() {
            fromCombo.currentIndex = root.fromIndex
            toCombo.currentIndex = root.toIndex
        }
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
                text: "单位换算"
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

        // ---- 类别 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: ["长度", "重量", "温度", "数据量"]
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 28
                    radius: 6
                    color: root.kind === modelData
                           ? root.accent
                           : (chipMouse.containsMouse ? root.panel : "transparent")
                    border.width: 1
                    border.color: root.kind === modelData ? root.accent : root.edge

                    Text {
                        anchors.centerIn: parent
                        text: modelData
                        color: root.kind === modelData ? "#ffffff" : root.fg
                        font.pixelSize: 12
                    }

                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.kind = modelData
                            root.fromIndex = 0
                            root.toIndex = root.kinds[modelData].length > 1 ? 1 : 0
                            root.remember()
                        }
                    }
                }
            }
        }

        // ---- 输入 + 单位 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: valueInput
                Layout.fillWidth: true
                text: root.inputText
                color: root.fg
                font.pixelSize: 18
                font.family: "Consolas"
                selectByMouse: true
                validator: DoubleValidator { locale: "C" }
                onTextChanged: {
                    root.inputText = text
                    root.remember()
                }
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: valueInput.activeFocus ? root.accent : root.edge
                }
            }

            ComboBox {
                id: fromCombo
                Layout.preferredWidth: 110
                model: root.units.map(function (u) { return u.name })
                // 不用 currentIndex: root.fromIndex —— 用户一选就会被内部赋值打断绑定，
                // 之后“对调单位”或换类别时下拉框就不同步了。改成显式同步（见底部 Connections）。
                Component.onCompleted: currentIndex = root.fromIndex
                onActivated: {
                    root.fromIndex = index
                    root.remember()
                }
            }
        }

        // ---- 换向 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 28
                radius: 6
                color: "transparent"

                Text {
                    anchors.centerIn: parent
                    text: "↓"
                    color: root.muted
                    font.pixelSize: 14
                }
            }

            Rectangle {
                Layout.preferredWidth: 90
                Layout.preferredHeight: 28
                radius: 6
                color: swapMouse.containsMouse ? root.accent : root.panel
                border.width: 1
                border.color: root.edge

                Text {
                    anchors.centerIn: parent
                    text: "对调单位"
                    color: swapMouse.containsMouse ? "#ffffff" : root.fg
                    font.pixelSize: 11
                }

                MouseArea {
                    id: swapMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        var tmp = root.fromIndex
                        root.fromIndex = root.toIndex
                        root.toIndex = tmp
                        root.remember()
                    }
                }
            }
        }

        // ---- 结果 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                radius: 6
                color: root.panel
                border.width: 1
                border.color: root.edge

                Text {
                    anchors.centerIn: parent
                    text: root.convert()
                    color: root.fg
                    font.pixelSize: 20
                    font.family: "Consolas"
                }
            }

            ComboBox {
                id: toCombo
                Layout.preferredWidth: 110
                model: root.units.map(function (u) { return u.name })
                Component.onCompleted: currentIndex = root.toIndex
                onActivated: {
                    root.toIndex = index
                    root.remember()
                }
            }
        }

        Item { Layout.fillHeight: true }

        Text {
            Layout.fillWidth: true
            text: kind === "温度"
                  ? "温度用标准公式换算（摄氏 / 华氏 / 开尔文）。"
                  : "数据量按 1024 进制；长度与重量按国际单位制换算。"
            color: root.muted
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }
    }
}
