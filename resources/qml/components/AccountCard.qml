import QtQuick
import QtQuick.Layouts
import ".."

// 「设备同步」页顶部的账号卡片。
//
// 账号的唯一用途是"找到同账号的其它设备"：登录后列出设备，
// 点「填入」把 host:port 写进下方的直连地址框。文件不经过服务器。
AppCard {
    id: root

    /// 用户点某台设备的「填入」，携带 "host:port"
    signal addressPicked(string address)

    ColumnLayout {
        width: parent.width
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                text: "账号"
                color: Style.text
                font.pixelSize: Style.fontSubtitle
                font.weight: Font.DemiBold
                font.family: Style.fontFamily
            }

            Rectangle {
                width: 7
                height: 7
                radius: 3.5
                color: account.loggedIn ? Style.success : Style.text3
            }

            Text {
                Layout.fillWidth: true
                text: account.loggedIn ? account.email : "未登录"
                color: account.loggedIn ? Style.text2 : Style.text3
                font.pixelSize: Style.fontCaption
                font.family: Style.fontFamily
                elide: Text.ElideRight
            }

            Text {
                visible: account.status.length > 0
                text: account.status
                color: Style.text3
                font.pixelSize: Style.fontMicro
                font.family: Style.fontFamily
            }
        }

        // ---- 未登录：邮箱 + 密码 ----
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: !account.loggedIn

            AppTextField {
                id: emailField
                Layout.fillWidth: true
                compact: true
                placeholder: "邮箱"
                leadingIcon: "user"
                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
            }

            AppTextField {
                id: passwordField
                Layout.fillWidth: true
                compact: true
                placeholder: "密码（至少 10 位）"
                leadingIcon: "lock"
                echoMode: TextInput.Password
                onAccepted: root.doLogin()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                AppButton {
                    text: "登录"
                    variant: "primary"
                    small: true
                    loading: account.busy
                    onClicked: root.doLogin()
                }

                AppButton {
                    text: "注册"
                    small: true
                    onClicked: root.doRegister()
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: "只用于找到设备；文件不经过服务器"
                    color: Style.text3
                    font.pixelSize: Style.fontMicro
                    font.family: Style.fontFamily
                }
            }
        }

        // ---- 已登录：设备名册 ----
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: account.loggedIn

            Repeater {
                model: account.devices

                delegate: Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 40
                    radius: Style.radiusControl
                    color: Style.surface2

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 8
                        spacing: 8

                        Text {
                            Layout.fillWidth: true
                            text: {
                                const name = modelData.name || "未命名设备"
                                const self = modelData.isSelf ? "（本机）" : ""
                                const state = modelData.state || "?"
                                return name + self + " · " + state
                            }
                            color: Style.text
                            font.pixelSize: Style.fontCaption
                            font.family: Style.fontFamily
                            elide: Text.ElideRight
                        }

                        Text {
                            text: account.addressAt(index).length > 0
                                  ? account.addressAt(index) : "—"
                            color: Style.text3
                            font.pixelSize: Style.fontMicro
                            font.family: Style.fontFamily
                        }

                        AppButton {
                            text: "填入"
                            variant: "soft"
                            small: true
                            // 端口没上报时 addressAt 会用默认端口兜底，
                            // 所以这里只看地址是否可用，不再依赖 lastPort。
                            enabled: account.addressAt(index).length > 0
                            onClicked: root.addressPicked(account.addressAt(index))
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                AppButton {
                    text: "刷新设备"
                    variant: "ghost"
                    small: true
                    onClicked: account.refreshDevices()
                }

                AppButton {
                    text: "退出登录"
                    variant: "ghost"
                    small: true
                    onClicked: account.logout()
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: account.serverUrl
                    color: Style.text3
                    font.pixelSize: Style.fontMicro
                    font.family: Style.fontFamily
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 260
                }
            }
        }
    }

    function doLogin() {
        account.login(emailField.text, passwordField.text)
    }

    function doRegister() {
        account.registerAccount(emailField.text, passwordField.text)
    }
}
