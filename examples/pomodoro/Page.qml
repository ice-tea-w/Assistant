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

    // ---- 阶段循环：专注 → 短休息 → … → 每 4 个换长休息 ----
    property string phase: "focus"           // focus / short / long
    property int    cycle: 0                 // 本轮已完成几个专注（0–3 循环）
    property int    todayCount: 0            // 今日完成的专注数
    property string todayKey: ""             // 用来判断是不是"今天"

    readonly property int shortBreakMin: 5
    readonly property int longBreakMin: 15

    readonly property string phaseLabel:
        phase === "focus" ? "专注中" : (phase === "long" ? "长休息" : "短休息")
    readonly property color phaseColor:
        phase === "focus" ? accent : (dark ? "#4f9d6a" : "#3f8f5c")

    // ---- 提示音（走宿主的 sound 服务，需要清单 permissions: ["sound"]）----
    property bool   soundEnabled: true
    property string soundPath: ""            // 空 = 系统默认提示音

    readonly property string soundLabel:
        soundPath === "" ? "系统默认提示音" : soundPath.split(/[\\/]/).pop()

    readonly property int totalSec:
        phase === "focus" ? workMinutes * 60
                          : (phase === "long" ? longBreakMin * 60 : shortBreakMin * 60)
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

    /// 设置专注时长（分钟）。输入框、快捷档位、恢复设置都走这里，只保留一个入口。
    function applyMinutes(m) {
        if (isNaN(m)) {
            minutesInput.text = workMinutes
            return
        }
        const v = Math.max(1, Math.min(180, Math.round(m)))
        workMinutes = v
        host.setSetting("workMinutes", v)
        reset()
        minutesInput.text = v
    }

    function finish() {
        running = false
        timer.stop()
        remainingSec = 0

        // 先响，再提示：声音是"到点"的第一信号
        if (soundEnabled) {
            var snd = host.service("sound")
            if (snd && !snd.play(soundPath))
                host.log("warn", "提示音播放失败：" + soundLabel)
        }

        var wasFocus = phase === "focus"
        var message = ""

        if (wasFocus) {
            cycle = cycle + 1
            todayCount = todayCount + 1
            saveStats()
            // 每 4 个专注换一次长休息
            var longBreak = (cycle % 4) === 0
            phase = longBreak ? "long" : "short"
            message = longBreak
                ? "第 " + cycle + " 个番茄完成，长休息 " + longBreakMin + " 分钟"
                : "专注完成，休息 " + shortBreakMin + " 分钟（今日 " + todayCount + " 个）"
        } else {
            phase = "focus"
            message = "休息结束，开始下一个专注"
        }

        // 自动进入下一阶段：番茄钟的节奏不该由用户手动推进
        remainingSec = totalSec
        var notify = host.service("notify")
        if (notify)
            notify.show(message)
        else
            host.toast(message)
        start()
    }

    /// 跳过当前阶段：不计数、不提醒，直接切到下一个（专注 ↔ 休息）
    function skipPhase() {
        timer.stop()
        running = false
        phase = phase === "focus" ? "short" : "focus"
        remainingSec = totalSec
    }

    function saveStats() {
        host.setSetting("todayDate", todayKey)
        host.setSetting("todayCount", todayCount)
        host.setSetting("cycle", cycle)
    }

    // ---- 提示音操作 ----
    function applySoundEnabled(on) {
        soundEnabled = on
        host.setSetting("soundEnabled", on)
    }

    function pickSound() {
        var snd = host.service("sound")
        if (!snd) {
            host.toast("宿主没有提供声音服务")
            return
        }
        var path = snd.pick()
        if (path === "")
            return                       // 用户取消
        soundPath = path
        host.setSetting("soundPath", path)
        snd.play(path)
    }

    function previewSound() {
        var snd = host.service("sound")
        if (snd && !snd.play(soundPath))
            host.toast("这个文件放不了（支持 wav / mp3 / wma）")
    }

    function clearSound() {
        soundPath = ""
        host.setSetting("soundPath", "")
        var snd = host.service("sound")
        if (snd)
            snd.stop()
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
        soundEnabled = host.setting("soundEnabled", true)
        soundPath = host.setting("soundPath", "")

        // 今日统计：跨天就清零（只信本地日期，不做时区花活）
        var now = new Date()
        todayKey = now.getFullYear() + "-" + (now.getMonth() + 1) + "-" + now.getDate()
        if (host.setting("todayDate", "") === todayKey) {
            todayCount = host.setting("todayCount", 0)
            cycle = host.setting("cycle", 0) % 4
        }

        // 生命周期：宿主在卸载本插件前会按逆序回收所有登记，包括这一条。
        // 声音同理——插件卸载时要把正在放的 MCI 设备关掉。
        host.onDispose(function () {
            timer.stop()
            var snd = host.service("sound")
            if (snd)
                snd.stop()
            host.log("info", "番茄钟清理：计时器已停止")
        })
    }

    color: bgColor

    // 用快捷档位或恢复设置改时长时，输入框要跟着变（用户正在输入时不要抢焦点）
    Connections {
        target: root
        function onWorkMinutesChanged() {
            if (!minutesInput.activeFocus)
                minutesInput.text = root.workMinutes
        }
    }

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
                text: "今日 " + root.todayCount + " 个 · 第 " + (root.cycle % 4 + 1) + "/4 个"
                color: root.muted
                font.pixelSize: 11
            }
            Text {
                text: root.running ? root.phaseLabel : "已暂停"
                color: root.running ? root.phaseColor : root.muted
                font.pixelSize: 11
            }
        }

        Item { Layout.fillHeight: true }

        // ---- 阶段 + 倒计时 ----
        Text {
            Layout.alignment: Qt.AlignHCenter
            text: root.phase === "focus"
                  ? "专注"
                  : (root.phase === "long" ? "长休息" : "短休息")
            color: root.phaseColor
            font.pixelSize: 12
            font.bold: true
        }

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
                color: root.phaseColor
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
                    { "label": "重置", "action": "reset" },
                    { "label": "跳过", "action": "skip" }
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
                            else if (modelData.action === "skip") root.skipPhase()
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

            // 可自由填写（1–180 分钟），不再限制在几个预设档位
            TextField {
                id: minutesInput
                Layout.preferredWidth: 64
                text: root.workMinutes
                enabled: !root.running
                horizontalAlignment: TextInput.AlignHCenter
                color: root.fg
                font.pixelSize: 13
                font.family: "Consolas"
                selectByMouse: true
                validator: IntValidator { bottom: 1; top: 180 }
                onEditingFinished: root.applyMinutes(parseInt(text))
                background: Rectangle {
                    color: root.panel
                    radius: 6
                    border.color: minutesInput.activeFocus ? root.accent : root.edge
                }
            }

            Text {
                text: "分钟（1–180）"
                color: root.muted
                font.pixelSize: 11
            }
        }

        // 常用档位做快捷入口；真正的来源是上面那个输入框
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 6

            Repeater {
                model: [15, 25, 45, 60]

                Rectangle {
                    width: 52
                    height: 24
                    radius: 6
                    color: root.workMinutes === modelData
                           ? root.accent
                           : (presetMouse.containsMouse ? root.panel : "transparent")
                    border.width: 1
                    border.color: root.workMinutes === modelData ? root.accent : root.edge

                    Text {
                        anchors.centerIn: parent
                        text: modelData
                        color: root.workMinutes === modelData ? "#ffffff" : root.fg
                        font.pixelSize: 11
                        font.family: "Consolas"
                    }

                    MouseArea {
                        id: presetMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.applyMinutes(modelData)
                    }
                }
            }
        }

        // ---- 提示音 ----
        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            spacing: 6

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 8

                // 开关（胶囊）
                Rectangle {
                    width: 64
                    height: 24
                    radius: 12
                    color: root.soundEnabled ? root.accent : root.panel
                    border.width: 1
                    border.color: root.soundEnabled ? root.accent : root.edge
                    opacity: root.soundEnabled ? 1 : 0.75

                    Text {
                        anchors.centerIn: parent
                        text: root.soundEnabled ? "提示音开" : "提示音关"
                        color: root.soundEnabled ? "#ffffff" : root.fg
                        font.pixelSize: 10
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.applySoundEnabled(!root.soundEnabled)
                    }
                }

                Text {
                    Layout.preferredWidth: 150
                    text: root.soundLabel
                    color: root.muted
                    font.pixelSize: 11
                    elide: Text.ElideMiddle
                }

                // 选音乐
                Rectangle {
                    width: 70
                    height: 24
                    radius: 6
                    color: pickMouse.containsMouse ? root.accent : root.panel
                    border.width: 1
                    border.color: root.edge
                    enabled: root.soundEnabled

                    Text {
                        anchors.centerIn: parent
                        text: "选音乐"
                        color: pickMouse.containsMouse ? "#ffffff" : root.fg
                        font.pixelSize: 11
                    }

                    MouseArea {
                        id: pickMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.pickSound()
                    }
                }

                // 试听
                Rectangle {
                    width: 46
                    height: 24
                    radius: 6
                    color: tryMouse.containsMouse ? root.accent : root.panel
                    border.width: 1
                    border.color: root.edge
                    enabled: root.soundEnabled

                    Text {
                        anchors.centerIn: parent
                        text: "试听"
                        color: tryMouse.containsMouse ? "#ffffff" : root.fg
                        font.pixelSize: 11
                    }

                    MouseArea {
                        id: tryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.previewSound()
                    }
                }

                // 恢复默认
                Rectangle {
                    width: 66
                    height: 24
                    radius: 6
                    color: resetMouse.containsMouse ? root.accent : root.panel
                    border.width: 1
                    border.color: root.edge
                    visible: root.soundPath !== ""

                    Text {
                        anchors.centerIn: parent
                        text: "默认铃声"
                        color: resetMouse.containsMouse ? "#ffffff" : root.fg
                        font.pixelSize: 11
                    }

                    MouseArea {
                        id: resetMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.clearSound()
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter
                horizontalAlignment: Text.AlignHCenter
                text: "支持的格式：wav / mp3 / wma；留空则播系统提示音。"
                color: root.muted
                font.pixelSize: 10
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
