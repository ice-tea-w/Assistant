// 答辩 PPT：填基本信息 + 选结构，生成「封面 / 目录 / 章节页 / 要点页 / 致谢」骨架。
// 版式与 .pptx 写入由宿主 pptx 服务完成（需要 permissions: ["fs.write"]）。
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

    readonly property var structures: ({
        "课程答辩": ["研究背景与意义", "研究内容与方法", "实验结果与分析", "结论与展望"],
        "项目汇报": ["项目背景与目标", "方案与实现", "成果与数据", "问题与下一步"],
        "技术分享": ["为什么做这件事", "核心思路", "实现细节", "踩坑与总结"],
        "读书报告": ["为什么读这本书", "核心观点", "精彩片段", "我的思考"]
    })

    readonly property var themeList: {
        var svc = host.service("pptx")
        return svc ? svc.themes()
                   : [{ "id": "business", "label": "商务蓝" },
                      { "id": "minimal", "label": "极简" },
                      { "id": "academic", "label": "学术绿" },
                      { "id": "dark", "label": "深色" }]
    }

    property string structure: "课程答辩"
    property string theme: "business"
    property string lastPath: ""

    // 表单值（从输入框同步过来）
    property string deckTitle: "毕业设计答辩"
    property string subtitle: ""
    property string presenter: ""
    property string advisor: ""
    property string org: ""
    property string dateText: ""

    function pad2(n) {
        return n < 10 ? "0" + n : "" + n
    }

    function chapters() {
        return root.structures[root.structure] || root.structures["课程答辩"]
    }

    function buildSpec() {
        var chaps = root.chapters()
        var slides = []

        // 目录
        var toc = []
        for (var i = 0; i < chaps.length; i++)
            toc.push(pad2(i + 1) + "　" + chaps[i])
        slides.push({ "kind": "content", "title": "目录", "bullets": toc })

        // 每章：章节页 + 要点页
        for (var j = 0; j < chaps.length; j++) {
            slides.push({ "kind": "section", "title": chaps[j],
                          "subtitle": "第 " + (j + 1) + " 部分" })
            slides.push({
                "kind": "content",
                "title": chaps[j],
                "subtitle": "（生成后请把下面的占位替换成你的内容）",
                "bullets": [
                    "要点 1：这一部分最想证明的结论",
                    "要点 2：支撑结论的数据、例子或图表",
                    "  - 图 / 表建议放这一页",
                    "要点 3：与下一部分的衔接"
                ]
            })
        }

        slides.push({ "kind": "end", "title": "谢谢", "subtitle": "请各位老师批评指正" })

        var who = [root.presenter, root.advisor ? "指导教师 " + root.advisor : "", root.org, root.dateText].filter(function (x) {
            return x && x.length > 0
        }).join(" · ")

        return {
            "theme": root.theme,
            "title": root.deckTitle,
            "subtitle": root.subtitle,
            "author": who,
            "footer": root.deckTitle,
            "slides": slides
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
        var path = svc.save(root.buildSpec(), root.deckTitle)
        if (path === "") {
            var err = svc.lastError
            if (err && err.length > 0)
                host.toast("生成失败：" + err)
            return
        }
        root.lastPath = path
        root.remember()
        host.toast("已生成 " + baseName(path))
    }

    function quickSave() {
        var svc = host.service("pptx")
        if (!svc) {
            host.toast("宿主没有提供 PPT 服务")
            return
        }
        var path = svc.saveTo(root.buildSpec(), "")
        if (path === "") {
            host.toast("生成失败：" + svc.lastError)
            return
        }
        root.lastPath = path
        root.remember()
        host.toast("已保存到 " + baseName(path))
    }

    function remember() {
        host.setSetting("defTitle", root.deckTitle)
        host.setSetting("defSubtitle", root.subtitle)
        host.setSetting("defPresenter", root.presenter)
        host.setSetting("defAdvisor", root.advisor)
        host.setSetting("defOrg", root.org)
        host.setSetting("defDate", root.dateText)
        host.setSetting("defStructure", root.structure)
        host.setSetting("pptTheme", root.theme)
    }

    function todayText() {
        var d = new Date()
        return d.getFullYear() + " 年 " + (d.getMonth() + 1) + " 月"
    }

    Component.onCompleted: {
        titleField.text = host.setting("defTitle", root.deckTitle)
        subField.text = host.setting("defSubtitle", root.subtitle)
        whoField.text = host.setting("defPresenter", "")
        advField.text = host.setting("defAdvisor", "")
        orgField.text = host.setting("defOrg", "")
        dateField.text = host.setting("defDate", root.todayText())
        root.structure = host.setting("defStructure", "课程答辩")
        root.theme = host.setting("pptTheme", "business")
    }

    color: bgColor

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: "答辩 PPT"
                color: root.fg
                font.pixelSize: 18
                font.bold: true
            }
            Text {
                text: "封面 + " + (root.chapters().length * 2 + 2) + " 页"
                color: root.muted
                font.pixelSize: 11
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "题目"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 48 }
            TextField {
                id: titleField
                Layout.fillWidth: true
                color: root.fg
                font.pixelSize: 13
                selectByMouse: true
                onTextChanged: root.deckTitle = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: titleField.activeFocus ? root.accent : root.edge
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "副标题"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 48 }
            TextField {
                id: subField
                Layout.fillWidth: true
                placeholderText: "例：基于 Qt 的桌面文件管理助手设计与实现"
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onTextChanged: root.subtitle = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: subField.activeFocus ? root.accent : root.edge
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "汇报人"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 48 }
            TextField {
                id: whoField
                Layout.fillWidth: true
                placeholderText: "例：张三"
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onTextChanged: root.presenter = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: whoField.activeFocus ? root.accent : root.edge
                }
            }
            Text { text: "指导老师"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 56 }
            TextField {
                id: advField
                Layout.fillWidth: true
                placeholderText: "例：李老师"
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onTextChanged: root.advisor = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: advField.activeFocus ? root.accent : root.edge
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: "学院"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 48 }
            TextField {
                id: orgField
                Layout.fillWidth: true
                placeholderText: "例：计算机科学与技术学院"
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onTextChanged: root.org = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: orgField.activeFocus ? root.accent : root.edge
                }
            }
            Text { text: "日期"; color: root.muted; font.pixelSize: 11; Layout.preferredWidth: 56 }
            TextField {
                id: dateField
                Layout.fillWidth: true
                color: root.fg
                font.pixelSize: 12
                selectByMouse: true
                onTextChanged: root.dateText = text
                onEditingFinished: root.remember()
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: dateField.activeFocus ? root.accent : root.edge
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text { text: "结构"; color: root.muted; font.pixelSize: 10 }

            Repeater {
                model: ["课程答辩", "项目汇报", "技术分享", "读书报告"]

                Rectangle {
                    width: 72
                    height: 26
                    radius: 6
                    color: root.structure === modelData
                           ? root.accent
                           : (structHover.containsMouse ? root.panel : "transparent")
                    border.width: 1
                    border.color: root.structure === modelData ? root.accent : root.edge

                    Text {
                        anchors.centerIn: parent
                        text: modelData
                        color: root.structure === modelData ? "#ffffff" : root.fg
                        font.pixelSize: 11
                    }

                    MouseArea {
                        id: structHover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.structure = modelData
                            host.setSetting("defStructure", root.structure)
                        }
                    }
                }
            }

            Item { Layout.fillWidth: true }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Text { text: "主题"; color: root.muted; font.pixelSize: 10 }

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

            Item { Layout.fillWidth: true }
        }

        Item { Layout.fillHeight: true }

        Text {
            Layout.fillWidth: true
            text: root.lastPath !== ""
                  ? "已生成：" + root.lastPath
                  : "生成的是骨架：章节与占位要点已经排好，你只需要替换内容。"
            color: root.lastPath !== "" ? root.accent : root.muted
            font.pixelSize: 10
            elide: Text.ElideMiddle
        }
    }
}
