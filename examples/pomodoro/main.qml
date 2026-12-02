// 番茄钟入口：默认时长与使用次数。
// 计时状态在 Page.qml 里（页面被缓存，切走再回来不会重置）。
import QtQml

QtObject {
    Component.onCompleted: {
        var openCount = host.setting("openCount", 0) + 1
        host.setSetting("openCount", openCount)
        host.log("info", "番茄钟已加载（第 " + openCount + " 次），默认专注 "
                 + host.setting("workMinutes", 25) + " 分钟")
    }
}
