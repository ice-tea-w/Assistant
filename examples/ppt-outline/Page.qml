// 大纲转 PPT：把提纲文本解析成幻灯片结构，再交给宿主 pptx 服务生成 .pptx。
// 插件不碰 OOXML——版式与文件写入都是宿主的事（需要 permissions: ["fs.write"]）。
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

    readonly property string sampleOutline:
        "项目汇报\n" +
        "2026 年度总结\n" +
        "\n" +
        "## 背景\n" +
        "# 我们做了什么\n" +
        "- 三个关键改进\n" +
        "- 一组可量化数据\n" +
        "\n" +
        "## 方法\n" +
        "# 实施路径\n" +
        "- 第一步：需求澄清\n" +
        "- 第二步：小步验证\n" +
        "  - 每次改动都可以回滚\n" +
        "- 第三步：发布与复盘\n" +
        "\n" +
        "## 结果\n" +
        "# 数据回顾\n" +
        "- 耗时下降 30%\n" +
        "- 满意度提升\n" +
        "\n" +
        "## 下一步\n" +
        "# 计划\n" +
        "- 扩展更多场景\n" +
        "- 完善文档"

    property string outlineText: ""
    property string theme: "business"
    property string lastPath: ""

    readonly property var themeList: {
        var svc = host.service("pptx")
        return svc ? svc.themes()
                   : [{ "id": "business", "label": "商务蓝" },
                      { "id": "minimal", "label": "极简" },
                      { "id": "academic", "label": "学术绿" },
                      { "id": "dark", "label": "深色" }]
    }

    // ---- 解析：把文本变成 {title, subtitle, slides[]} ----
    function parseOutline(text) {
        var lines = String(text).split("\n")
        var title = ""
        var subtitle = ""
        var slides = []
        var current = null
        var sawSlide = false

        for (var i = 0; i < lines.length; i++) {
            var line = lines[i].replace(/\s+$/, "")
            var t = line.trim()
            if (t === "")
                continue
            if (t.indexOf("## ") === 0) {
                slides.push({ "kind": "section", "title": t.substring(3).trim(), "bullets": [] })
                current = null
                sawSlide = true
                continue
            }
            if (t.indexOf("# ") === 0) {
                current = { "kind": "content", "title": t.substring(2).trim(), "bullets": [] }
                slides.push(current)
                sawSlide = true
                continue
            }
            if (!sawSlide) {
                if (title === "")
                    title = t
                else if (subtitle === "")
                    subtitle = t
                continue
            }
            if (!current) {
                // 章节页后直接跟要点：补一页空标题内容页，避免要点丢失
                current = { "kind": "content", "title": "", "bullets": [] }
                slides.push(current)
            }
            current.bullets.push(line)
        }

        if (title === "") {
            for (var j = 0; j < slides.length; j++) {
                if (slides[j].title !== "") { title = slides[j].title; break }
            }
        }
        if (title === "")
            title = "演示文稿"
        return { "title": title, "subtitle": subtitle, "slides": slides }
    }

    readonly property var parsed: parseOutline(outlineText)
    readonly property int totalPages: 1 + parsed.slides.length

    function spec() {
        return {
            "theme": root.theme,
            "title": root.parsed.title,
            "subtitle": root.parsed.subtitle,
            "author": "",
            "footer": root.parsed.title,
            "slides": root.parsed.slides
        }
    }

    function baseName(path) {
        return String(path).split(/[\\/]/).pop()
    }

    function generate() {
        var svc = host.service("pptx")
        if (!svc) {
            host.toast("宿主没有提供 PPT 服务")
            return
        }
        if (root.parsed.slides.length === 0) {
            host.toast("至少要有一页：写 `# 标题` 开一页")
            return
        }
        var path = svc.save(root.spec(), root.parsed.title)
        if (path === "") {
            var err = svc.lastError
            if (err && err.length > 0)
                host.toast("生成失败：" + err)
            return                     // 用户取消：不打扰
        }
        root.lastPath = path
        host.toast("已生成 " + baseName(path))
    }

    function quickSave() {
        var svc = host.service("pptx")
        if (!svc) {
            host.toast("宿主没有提供 PPT 服务")
            return
        }
        if (root.parsed.slides.length === 0) {
            host.toast("至少要有一页：写 `# 标题` 开一页")
            return
        }
        var path = svc.saveTo(root.spec(), "")
        if (path === "") {
            host.toast("生成失败：" + svc.lastError)
            return
        }
        root.lastPath = path
        host.toast("已保存到 " + baseName(path))
    }

    function loadSample() {
        outlineInput.text = root.sampleOutline
        root.remember()
    }

    function remember() {
        host.setSetting("pptOutline", outlineInput.text)
        host.setSetting("pptTheme", root.theme)
    }

    Component.onCompleted: {
        outlineInput.text = host.setting("pptOutline", root.sampleOutline)
        root.theme = host.setting("pptTheme", "business")
    }

    color: bgColor

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                Layout.fillWidth: true
                text: "大纲转 PPT"
                color: root.fg
                font.pixelSize: 18
                font.bold: true
            }

            Text {
                text: "封面 + " + root.parsed.slides.length + " 页"
                color: root.muted
                font.pixelSize: 11
            }
        }

        Text {
            Layout.fillWidth: true
            text: "第一行标题、第二行副标题；`# 标题` 开一页；`## 标题` 章节页；`- 要点`（缩进两格是子要点）"
            color: root.muted
            font.pixelSize: 10
            wrapMode: Text.Wrap
        }

        TextArea {
            id: outlineInput
            Layout.fillWidth: true
            Layout.fillHeight: true
            placeholderText: "在这里写提纲…（点「示例」看写法）"
            color: root.fg
            font.pixelSize: 13
            font.family: "Consolas"
            wrapMode: TextArea.WrapAnywhere
            selectByMouse: true
            onTextChanged: root.outlineText = text
            onEditingFinished: root.remember()
            background: Rectangle {
                color: root.panel
                radius: 6
                border.color: outlineInput.activeFocus ? root.accent : root.edge
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text {
                text: "主题"
                color: root.muted
                font.pixelSize: 10
            }

            Repeater {
                model: root.themeList

                Rectangle {
                    width: 64
                    height: 26
                    radius: 6
                    color: root.theme === modelData.id
                           ? root.accent
                           : (themeHover.containsMouse ? root.panel : "transparent")
                    border.width: 1
                    border.color: root.theme === modelData.id ? root.accent : root.edge

                    Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: root.theme === modelData.id ? "#ffffff" : root.fg
                        font.pixelSize: 11
                    }

                    MouseArea {
                        id: themeHover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.theme = modelData.id
                            host.setSetting("pptTheme", root.theme)
                        }
                    }
                }
            }

            Item { Layout.fillWidth: true }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                Layout.preferredWidth: 104
                Layout.preferredHeight: 32
                radius: 6
                color: genHover.containsMouse ? root.accent : root.panel
                border.width: 1
                border.color: root.edge

                Text {
                    anchors.centerIn: parent
                    text: "生成 PPT…"
                    color: genHover.containsMouse ? "#ffffff" : root.fg
                    font.pixelSize: 12
                }

                MouseArea {
                    id: genHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.generate()
                }
            }

            Rectangle {
                Layout.preferredWidth: 104
                Layout.preferredHeight: 32
                radius: 6
                color: quickHover.containsMouse ? root.accent : root.panel
                border.width: 1
                border.color: root.edge

                Text {
                    anchors.centerIn: parent
                    text: "存到文档目录"
                    color: quickHover.containsMouse ? "#ffffff" : root.fg
                    font.pixelSize: 11
                }

                MouseArea {
                    id: quickHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.quickSave()
                }
            }

            Rectangle {
                Layout.preferredWidth: 56
                Layout.preferredHeight: 32
                radius: 6
                color: sampleHover.containsMouse ? root.accent : root.panel
                border.width: 1
                border.color: root.edge

                Text {
                    anchors.centerIn: parent
                    text: "示例"
                    color: sampleHover.containsMouse ? "#ffffff" : root.fg
                    font.pixelSize: 12
                }

                MouseArea {
                    id: sampleHover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.loadSample()
                }
            }

            Item { Layout.fillWidth: true }
        }

        Text {
            Layout.fillWidth: true
            text: root.lastPath !== ""
                  ? "已生成：" + root.lastPath
                  : "「生成 PPT…」选位置；「存到文档目录」直接放到 文档/AssistantPPT。"
            color: root.lastPath !== "" ? root.accent : root.muted
            font.pixelSize: 10
            elide: Text.ElideMiddle
        }
    }
}
