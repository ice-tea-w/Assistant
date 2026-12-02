// 文本工具：纯本地文本处理，不联网、不读写文件。
//
// 想抄的时候注意三件事（docs/plugins/README.md §5.2）：
//   1. 根元素填满内容区，不要自己设 width/height；
//   2. 只 import QtQuick / QtQuick.Controls / QtQuick.Layouts，别依赖宿主的 import 路径；
//   3. 配色自己来，用 host.isDark 判断（宿主的 Style 单例拿不到）。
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
    readonly property color line:    dark ? "#2a2a2a" : "#e8e8e8"

    color: bgColor

    // ---- 文本变换 ------------------------------------------------------------

    function applyOp(mode) {
        var text = input.text
        var lines = text.split("\n")
        var out = ""

        if (mode === "upper") {
            out = text.toUpperCase()
        } else if (mode === "lower") {
            out = text.toLowerCase()
        } else if (mode === "capitalize") {
            // 只把每行第一个字符大写，其余保持原样
            out = lines.map(function (line) {
                return line.length ? line.charAt(0).toUpperCase() + line.slice(1) : line
            }).join("\n")
        } else if (mode === "title") {
            out = text.toLowerCase().replace(/(^|\s)(\S)/g, function (m, sp, ch) {
                return sp + ch.toUpperCase()
            })
        } else if (mode === "trim") {
            out = lines.map(function (line) { return line.trim() }).join("\n")
        } else if (mode === "blank") {
            out = lines.filter(function (line) { return line.trim().length > 0 }).join("\n")
        } else if (mode === "dedupe") {
            // Map 而不是 {}：键里出现 "__proto__" 之类的行名时对象字面量会出事
            var seen = new Map()
            var kept = []
            for (var i = 0; i < lines.length; i++) {
                if (!seen.has(lines[i])) {
                    seen.set(lines[i], true)
                    kept.push(lines[i])
                }
            }
            out = kept.join("\n")
        } else if (mode === "reverse") {
            out = lines.slice().reverse().join("\n")
        } else if (mode === "sort") {
            out = lines.slice().sort(function (a, b) { return a.localeCompare(b) }).join("\n")
        } else if (mode === "urlenc") {
            out = encodeURIComponent(text)
        } else if (mode === "urldec") {
            try { out = decodeURIComponent(text) } catch (e) { out = "解码失败：不是合法的 URL 编码" }
        } else if (mode === "b64enc") {
            out = base64Encode(text)
        } else if (mode === "b64dec") {
            out = base64Decode(text)
        } else if (mode === "htmlenc") {
            out = text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                        .replace(/>/g, "&gt;").replace(/"/g, "&quot;")
        } else if (mode === "htmldec") {
            out = text.replace(/&quot;/g, '"').replace(/&gt;/g, ">")
                        .replace(/&lt;/g, "<").replace(/&amp;/g, "&")
        } else if (mode === "camel") {
            out = words(text).map(function (w, i) {
                return i === 0 ? w.toLowerCase()
                               : w.charAt(0).toUpperCase() + w.slice(1).toLowerCase()
            }).join("")
        } else if (mode === "snake") {
            out = words(text).map(function (w) { return w.toLowerCase() }).join("_")
        } else if (mode === "kebab") {
            out = words(text).map(function (w) { return w.toLowerCase() }).join("-")
        } else if (mode === "constant") {
            out = words(text).map(function (w) { return w.toUpperCase() }).join("_")
        }

        output.text = out
    }

    /// 拆词：按非字母数字切，同时把 camelCase / HTTPServer 拆开。
    function words(text) {
        return text
            .replace(/([a-z0-9])([A-Z])/g, "$1 $2")
            .replace(/([A-Z]+)([A-Z][a-z])/g, "$1 $2")
            .split(/[^A-Za-z0-9\u4e00-\u9fa5]+/)
            .filter(function (w) { return w.length > 0 })
    }

    // ---- Base64：QML 没有 btoa/atob，这里按 UTF-8 字节自己写 ----------------

    function utf8Bytes(text) {
        var bytes = []
        var s = ""
        try {
            s = unescape(encodeURIComponent(text))   // 每个字符 = 一个字节
        } catch (e) {
            s = text                                  // 退化成按 UTF-16 低字节处理
        }
        for (var i = 0; i < s.length; i++)
            bytes.push(s.charCodeAt(i) & 0xff)
        return bytes
    }

    function bytesUtf8(bytes) {
        var s = ""
        for (var i = 0; i < bytes.length; i++)
            s += String.fromCharCode(bytes[i])
        try {
            return decodeURIComponent(escape(s))
        } catch (e) {
            return s
        }
    }

    function base64Encode(text) {
        var chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
        var b = utf8Bytes(text)
        var out = ""
        for (var i = 0; i < b.length; i += 3) {
            var b0 = b[i]
            var b1 = i + 1 < b.length ? b[i + 1] : 0
            var b2 = i + 2 < b.length ? b[i + 2] : 0
            out += chars.charAt(b0 >> 2)
            out += chars.charAt(((b0 & 3) << 4) | (b1 >> 4))
            out += (i + 1 < b.length) ? chars.charAt(((b1 & 15) << 2) | (b2 >> 6)) : "="
            out += (i + 2 < b.length) ? chars.charAt(b2 & 63) : "="
        }
        return out
    }

    function base64Decode(text) {
        var chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
        var clean = text.replace(/[\s=]/g, "")
        if (/[^A-Za-z0-9+\/]/.test(clean))
            return "解码失败：不是合法的 Base64"
        var bytes = []
        for (var i = 0; i < clean.length; i += 4) {
            var n0 = chars.indexOf(clean.charAt(i))
            var n1 = chars.indexOf(clean.charAt(i + 1))
            var n2 = i + 2 < clean.length ? chars.indexOf(clean.charAt(i + 2)) : 0
            var n3 = i + 3 < clean.length ? chars.indexOf(clean.charAt(i + 3)) : 0
            bytes.push((n0 << 2) | (n1 >> 4))
            if (i + 2 < clean.length)
                bytes.push(((n1 & 15) << 4) | (n2 >> 2))
            if (i + 3 < clean.length)
                bytes.push(((n2 & 3) << 6) | n3)
        }
        return bytesUtf8(bytes)
    }

    // ---- 统计与复制 ----------------------------------------------------------

    function stats() {
        var t = output.text
        if (t.length === 0)
            return "还没有结果"
        var lines = t.split("\n").length
        var noSpace = t.replace(/\s/g, "").length
        var words = t.trim().split(/\s+/).filter(function (w) { return w.length > 0 }).length
        var cjk = (t.match(/[\u4e00-\u9fa5]/g) || []).length
        return t.length + " 字符 · " + noSpace + " 不含空白 · " + lines + " 行 · "
             + words + " 词 · " + cjk + " 汉字"
    }

    function copyResult() {
        if (output.text.length === 0) {
            host.toast("还没有结果")
            return
        }
        var clip = host.service("clipboard")
        if (clip && clip.write(output.text))
            host.toast("已复制结果")
        else
            host.toast("剪贴板不可用")
    }

    // ---- 界面 ----------------------------------------------------------------

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                text: "文本工具"
                color: fg
                font.pixelSize: 18
                font.bold: true
                Layout.fillWidth: true
            }

            Text {
                text: host.appVersion
                color: muted
                font.pixelSize: 11
            }
        }

        TextArea {
            id: input
            Layout.fillWidth: true
            Layout.fillHeight: true
            placeholderText: "在这里粘贴文本…"
            color: fg
            font.pixelSize: 13
            wrapMode: TextArea.WrapAnywhere
            background: Rectangle {
                color: panel
                radius: 6
                border.color: input.activeFocus ? accent : edge
            }
        }

        // 分组按钮：同一行用一个小标题 + Flow，避免十几颗按钮糊成一片
        Repeater {
            model: [
                { "title": "大小写", "items": [
                    { "id": "upper", "label": "全部大写" },
                    { "id": "lower", "label": "全部小写" },
                    { "id": "capitalize", "label": "句首大写" },
                    { "id": "title", "label": "每词大写" } ] },
                { "title": "行处理", "items": [
                    { "id": "trim", "label": "去首尾空白" },
                    { "id": "blank", "label": "去空行" },
                    { "id": "dedupe", "label": "去重行" },
                    { "id": "reverse", "label": "反转行" },
                    { "id": "sort", "label": "排序行" } ] },
                { "title": "编码", "items": [
                    { "id": "urlenc", "label": "URL 编码" },
                    { "id": "urldec", "label": "URL 解码" },
                    { "id": "b64enc", "label": "Base64 编码" },
                    { "id": "b64dec", "label": "Base64 解码" },
                    { "id": "htmlenc", "label": "HTML 转义" },
                    { "id": "htmldec", "label": "HTML 还原" } ] },
                { "title": "命名", "items": [
                    { "id": "camel", "label": "camelCase" },
                    { "id": "snake", "label": "snake_case" },
                    { "id": "kebab", "label": "kebab-case" },
                    { "id": "constant", "label": "CONSTANT" } ] }
            ]

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4

                Text {
                    text: modelData.title
                    color: muted
                    font.pixelSize: 10
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6

                    Repeater {
                        model: modelData.items

                        delegate: Rectangle {
                            width: 88
                            height: 28
                            radius: 6
                            color: hover.containsMouse ? accent : panel
                            border.color: edge

                            Text {
                                anchors.centerIn: parent
                                text: modelData.label
                                color: hover.containsMouse ? "#ffffff" : fg
                                font.pixelSize: 11
                            }

                            MouseArea {
                                id: hover
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.applyOp(modelData.id)
                            }
                        }
                    }
                }
            }
        }

        // 输入/输出之间的快捷动作
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Rectangle {
                Layout.preferredWidth: 96
                Layout.preferredHeight: 28
                radius: 6
                color: swapHover.containsMouse ? accent : panel
                border.color: edge

                Text {
                    anchors.centerIn: parent
                    text: "结果 → 输入"
                    color: swapHover.containsMouse ? "#ffffff" : fg
                    font.pixelSize: 11
                }

                MouseArea {
                    id: swapHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (output.text.length > 0) {
                            input.text = output.text
                            output.text = ""
                        }
                    }
                }
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                Layout.preferredWidth: 84
                Layout.preferredHeight: 28
                radius: 6
                color: copyHover.containsMouse ? accent : panel
                border.color: edge

                Text {
                    anchors.centerIn: parent
                    text: "复制结果"
                    color: copyHover.containsMouse ? "#ffffff" : fg
                    font.pixelSize: 11
                }

                MouseArea {
                    id: copyHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.copyResult()
                }
            }

            Rectangle {
                Layout.preferredWidth: 56
                Layout.preferredHeight: 28
                radius: 6
                color: clearHover.containsMouse ? accent : panel
                border.color: edge

                Text {
                    anchors.centerIn: parent
                    text: "清空"
                    color: clearHover.containsMouse ? "#ffffff" : fg
                    font.pixelSize: 11
                }

                MouseArea {
                    id: clearHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        input.text = ""
                        output.text = ""
                    }
                }
            }
        }

        TextArea {
            id: output
            Layout.fillWidth: true
            Layout.fillHeight: true
            readOnly: true
            placeholderText: "结果…"
            color: fg
            font.pixelSize: 13
            wrapMode: TextArea.WrapAnywhere
            background: Rectangle {
                color: panel
                radius: 6
                border.color: edge
            }
        }

        Text {
            text: stats()
            color: muted
            font.pixelSize: 11
        }
    }
}
