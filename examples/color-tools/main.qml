// 颜色工具入口：只恢复上次用过的颜色，界面在 Page.qml。
// 这个插件演示「服务注入」：清单声明 clipboard.write + inject ["clipboard","settings"]，
// 宿主才会给 clipboard 服务；没声明就根本拿不到对象（而不是调用时静默失败）。
import QtQml

QtObject {
    property string lastHex: "#3a6ea5"

    Component.onCompleted: {
        lastHex = host.setting("lastHex", "#3a6ea5")
        host.log("info", "颜色工具已加载，上次颜色 " + lastHex)

        // 详情页里可以点「运行」：把当前颜色复制到剪贴板
        host.addExtension("commands", {
            id: "colortools.copyLast",
            title: "复制上次用的颜色",
            keyword: "color",
            run: function () {
                // 读设置而不是读 lastHex 属性：页面改颜色时只写设置，主对象不参与。
                var hex = host.setting("lastHex", lastHex)
                var clip = host.service("clipboard")
                if (clip && clip.write(hex))
                    host.toast("已复制 " + hex)
                else
                    host.toast("剪贴板不可用")
            }
        })
    }

    function remember(hex) {
        lastHex = hex
        host.setSetting("lastHex", hex)
    }
}
