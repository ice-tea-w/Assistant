// 大纲转 PPT：只做"内容 → 结构"，版式与文件生成交给宿主的 pptx 服务。
import QtQml

QtObject {
    Component.onCompleted: {
        var svc = host.service("pptx")
        host.log("info", "大纲转 PPT 已加载；PPT 服务：" + (svc ? "可用" : "不可用"))
        host.onDispose(function () {
            host.log("info", "大纲转 PPT 已卸载")
        })
    }
}
