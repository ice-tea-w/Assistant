// 单位换算入口：只记上次用的类别和单位。
import QtQml

QtObject {
    Component.onCompleted: {
        host.log("info", "单位换算已加载，宿主 " + host.appVersion)
    }
}
