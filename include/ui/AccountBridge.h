#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

namespace Account { class Client; }

/// 「设备同步」页里的账号区块：登录 / 注册 / 设备名册。
///
/// 刻意做得很薄：所有网络与凭据逻辑在 Account::Client，这里只做
/// 状态聚合和 QML 需要的字符串转换。
class AccountBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool         loggedIn  READ loggedIn  NOTIFY stateChanged)
    Q_PROPERTY(QString      email     READ email     NOTIFY stateChanged)
    Q_PROPERTY(QString      status    READ status    NOTIFY stateChanged)
    Q_PROPERTY(bool         busy      READ busy      NOTIFY stateChanged)
    Q_PROPERTY(QString      serverUrl READ serverUrl NOTIFY stateChanged)
    Q_PROPERTY(QVariantList devices   READ devices   NOTIFY devicesChanged)

public:
    explicit AccountBridge(Account::Client *client, int defaultPort = 45871,
                           QObject *parent = nullptr);

    bool         loggedIn() const;
    QString      email() const;
    QString      status() const;
    bool         busy() const;
    QString      serverUrl() const;
    QVariantList devices() const;

    Q_INVOKABLE void login(const QString &email, const QString &password);
    Q_INVOKABLE void registerAccount(const QString &email, const QString &password);
    Q_INVOKABLE void logout();
    Q_INVOKABLE void refreshDevices();

    /// 第 index 台设备的可填地址（"host:port"）；没有可用端口时返回空。
    Q_INVOKABLE QString addressAt(int index) const;
    Q_INVOKABLE QString nameAt(int index) const;
    Q_INVOKABLE bool    isSelfAt(int index) const;

signals:
    void stateChanged();
    void devicesChanged();
    /// 登录成功后，页面可以做一次默认动作（例如刷新设备列表）
    void loginSucceeded(const QString &email);

private:
    Account::Client *m_client = nullptr;
    int              m_defaultPort = 45871;
    QString          m_status;
    bool             m_busy = false;
    QVariantList     m_devices;
};
