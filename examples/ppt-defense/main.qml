import QtQml

QtObject {
    Component.onCompleted: {
        var svc = host.service("pptx")
        host.log("info", "答辩 PPT 已加载；PPT 服务：" + (svc ? "可用" : "不可用"))
        host.onDispose(function () {
            host.log("info", "答辩 PPT 已卸载")
        })
    }
}
