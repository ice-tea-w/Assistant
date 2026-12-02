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

        var hist = host.setting("history", "")
        history = hist ? hist.split(",").filter(function (h) { return h !== "" }) : []
        ready = true
    }

    // ---- 其它常见格式 --------------------------------------------------------

    function hexOf(rr, gg, bb) {
        return "#" + pad(rr.toString(16)) + pad(gg.toString(16)) + pad(bb.toString(16))
    }

    function rgbToHsl() {
        var rr = r / 255, gg = g / 255, bb = b / 255
        var max = Math.max(rr, gg, bb)
        var min = Math.min(rr, gg, bb)
        var l = (max + min) / 2
        var h = 0, s = 0
        if (max !== min) {
            var d = max - min
            s = l > 0.5 ? d / (2 - max - min) : d / (max + min)
            if (max === rr)      h = (gg - bb) / d + (gg < bb ? 6 : 0)
            else if (max === gg) h = (bb - rr) / d + 2
            else                 h = (rr - gg) / d + 4
            h /= 6
        }
        return { h: Math.round(h * 360), s: Math.round(s * 100), l: Math.round(l * 100) }
    }

    function rgbToHsv() {
        var rr = r / 255, gg = g / 255, bb = b / 255
        var max = Math.max(rr, gg, bb)
        var min = Math.min(rr, gg, bb)
        var d = max - min
        var h = 0
        if (d !== 0) {
            if (max === rr)      h = ((gg - bb) / d + (gg < bb ? 6 : 0)) / 6
            else if (max === gg) h = ((bb - rr) / d + 2) / 6
            else                 h = ((rr - gg) / d + 4) / 6
        }
        return {
            h: Math.round(h * 360),
            s: Math.round((max === 0 ? 0 : d / max) * 100),
            v: Math.round(max * 100)
        }
    }

    function rgbToCmyk() {
        var rr = r / 255, gg = g / 255, bb = b / 255
        var k = 1 - Math.max(rr, gg, bb)
        if (k >= 1)
            return { c: 0, m: 0, y: 0, k: 100 }
        return {
            c: Math.round((1 - rr - k) / (1 - k) * 100),
            m: Math.round((1 - gg - k) / (1 - k) * 100),
            y: Math.round((1 - bb - k) / (1 - k) * 100),
            k: Math.round(k * 100)
        }
    }

    /// HSL（0–360 / 0–100 / 0–100）→ RGB 0–255，配色建议用
    function hslToRgb(hh, ss, ll) {
        var h = ((hh % 360) + 360) % 360 / 360
        var s = ss / 100
        var l = ll / 100
        if (s === 0) {
            var v = Math.round(l * 255)
            return { r: v, g: v, b: v }
        }
        var q = l < 0.5 ? l * (1 + s) : l + s - l * s
        var p = 2 * l - q
        function hue(t) {
            if (t < 0) t += 1
            if (t > 1) t -= 1
            if (t < 1 / 6) return p + (q - p) * 6 * t
            if (t < 1 / 2) return q
            if (t < 2 / 3) return p + (q - p) * (2 / 3 - t) * 6
            return p
        }
        return {
            r: Math.round(hue(h + 1 / 3) * 255),
            g: Math.round(hue(h) * 255),
            b: Math.round(hue(h - 1 / 3) * 255)
        }
    }

    function paletteOf() {
        var c = rgbToHsl()
        var list = [
            { "label": "类似", "hex": hexOf(hslToRgb(c.h - 30, c.s, c.l).r, hslToRgb(c.h - 30, c.s, c.l).g, hslToRgb(c.h - 30, c.s, c.l).b) },
            { "label": "本色", "hex": hex },
            { "label": "类似", "hex": hexOf(hslToRgb(c.h + 30, c.s, c.l).r, hslToRgb(c.h + 30, c.s, c.l).g, hslToRgb(c.h + 30, c.s, c.l).b) },
            { "label": "互补", "hex": hexOf(hslToRgb(c.h + 180, c.s, c.l).r, hslToRgb(c.h + 180, c.s, c.l).g, hslToRgb(c.h + 180, c.s, c.l).b) }
        ]
        return list
    }

    function copyText(text) {
        var clip = host.service("clipboard")
        if (clip && clip.write(text))
            host.toast("已复制 " + text)
        else
            host.toast("剪贴板不可用")
    }

    color: bgColor

    onRChanged: persist()
    onGChanged: persist()
    onBChanged: persist()

    property bool ready: false
    property var history: []
    function persist() {
        if (!ready)
            return
        host.setSetting("lastHex", hex)

        // 最近颜色：当前色放最前，去重，最多 8 个
        var list = [hex]
        for (var i = 0; i < history.length && list.length < 8; i++) {
            if (history[i] !== hex)
                list.push(history[i])
        }
        history = list
        host.setSetting("history", list.join(","))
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
                    else
                        rgbInput.text = root.hex
                }
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: rgbInput.activeFocus ? root.accent : root.edge
                }
            }

            Text {
                text: "当前 " + root.r + ", " + root.g + ", " + root.b
                color: root.muted
                font.pixelSize: 11
                font.family: "Consolas"
            }
        }

        // ---- 其它格式（点一下复制）----
        Flow {
            Layout.fillWidth: true
            spacing: 6

            Repeater {
                model: {
                    var hsl = root.rgbToHsl()
                    var hsv = root.rgbToHsv()
                    var cmyk = root.rgbToCmyk()
                    return [
                        { "label": "HEX",  "value": root.hex },
                        { "label": "RGB",  "value": root.r + ", " + root.g + ", " + root.b },
                        { "label": "HSL",  "value": hsl.h + ", " + hsl.s + "%, " + hsl.l + "%" },
                        { "label": "HSV",  "value": hsv.h + ", " + hsv.s + "%, " + hsv.v + "%" },
                        { "label": "CMYK", "value": cmyk.c + ", " + cmyk.m + ", " + cmyk.y + ", " + cmyk.k }
                    ]
                }

                Rectangle {
                    width: labelText.width + valueText.width + 22
                    height: 26
                    radius: 6
                    color: fmtHover.containsMouse ? root.accent : root.panel
                    border.width: 1
                    border.color: root.edge

                    Row {
                        anchors.centerIn: parent
                        spacing: 6

                        Text {
                            id: labelText
                            text: modelData.label
                            color: fmtHover.containsMouse ? "#ffffff" : root.muted
                            font.pixelSize: 10
                        }

                        Text {
                            id: valueText
                            text: modelData.value
                            color: fmtHover.containsMouse ? "#ffffff" : root.fg
                            font.pixelSize: 11
                            font.family: "Consolas"
                        }
                    }

                    MouseArea {
                        id: fmtHover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.copyText(modelData.value)
                    }
                }
            }
        }

        // ---- 配色建议 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text {
                text: "配色"
                color: root.muted
                font.pixelSize: 10
            }

            Repeater {
                model: root.paletteOf()

                Rectangle {
                    Layout.preferredWidth: 40
                    Layout.preferredHeight: 26
                    radius: 6
                    color: modelData.hex
                    border.width: 1
                    border.color: root.edge

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.fromHex(modelData.hex)
                    }
                }
            }

            Text {
                text: "（点色块套用）"
                color: root.muted
                font.pixelSize: 10
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
        }

        // ---- 最近颜色 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text {
                text: "最近"
                color: root.muted
                font.pixelSize: 10
            }

            Repeater {
                model: root.history

                Rectangle {
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 24
                    radius: 4
                    color: modelData
                    border.width: modelData === root.hex ? 2 : 1
                    border.color: modelData === root.hex ? root.accent : root.edge

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.fromHex(modelData)
                    }
                }
            }

            Text {
                text: root.history.length === 0 ? "（改颜色后自动记录）" : ""
                color: root.muted
                font.pixelSize: 10
                Layout.fillWidth: true
            }
        }

        Item { Layout.fillHeight: true }

        Text {
            Layout.fillWidth: true
            text: "所有格式点一下即复制；最近颜色与上次颜色都会记住（host.setting）。"
            color: root.muted
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }
    }
}
