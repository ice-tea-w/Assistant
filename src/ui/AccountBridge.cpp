#include "ui/AccountBridge.h"

#include "core/net/AccountClient.h"

#include <QVariantMap>

AccountBridge::AccountBridge(Account::Client *client, int defaultPort, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_defaultPort(defaultPort > 0 ? defaultPort : 45871)
{
    if (!m_client)
        return;

    connect(m_client, &Account::Client::authSucceeded, this, [this] {
        m_busy = false;
        m_status = QStringLiteral("已登录");
        emit stateChanged();
        emit loginSucceeded(m_client->email());
        // 上报本机同步端口：对端才知道该连哪儿。IP 由服务端从 TCP 对端取。
        m_client->reportAddress(m_defaultPort);
        m_client->fetchDevices();
    });
    connect(m_client, &Account::Client::authFailed, this,
            [this](const QString &, const QString &message) {
                m_busy = false;
                m_status = message;
                emit stateChanged();
            });

    connect(m_client, &Account::Client::devicesChanged, this,
            [this](const QVariantList &devices) {
                m_devices = devices;
                emit devicesChanged();
            });
    connect(m_client, &Account::Client::devicesFailed, this,
            [this](const QString &message) {
                m_status = message;
                emit stateChanged();
            });

    connect(m_client, &Account::Client::sessionRestored, this, [this] {
        m_status = QStringLiteral("已登录");
        emit stateChanged();
        m_client->reportAddress(m_defaultPort);
        m_client->fetchDevices();
    });
    connect(m_client, &Account::Client::sessionLost, this,
            [this](const QString &reason) {
                m_busy = false;
                m_devices.clear();
                m_status = reason;
                emit devicesChanged();
                emit stateChanged();
            });
}

bool AccountBridge::loggedIn() const
{
    return m_client && m_client->loggedIn();
}

QString AccountBridge::email() const
{
    return m_client ? m_client->email() : QString();
}

QString AccountBridge::status() const
{
    return m_status;
}

bool AccountBridge::busy() const
{
    return m_busy;
}

QString AccountBridge::serverUrl() const
{
    return m_client ? m_client->serverUrl().toString() : QString();
}

QVariantList AccountBridge::devices() const
{
    return m_devices;
}

void AccountBridge::login(const QString &email, const QString &password)
{
    if (!m_client)
        return;
    if (email.trimmed().isEmpty() || password.isEmpty()) {
        m_status = QStringLiteral("请填写邮箱和密码");
        emit stateChanged();
        return;
    }

    m_busy = true;
    m_status = QStringLiteral("正在登录…");
    emit stateChanged();
    m_client->login(email, password);
}

void AccountBridge::registerAccount(const QString &email, const QString &password)
{
    if (!m_client)
        return;
    if (email.trimmed().isEmpty() || password.isEmpty()) {
        m_status = QStringLiteral("请填写邮箱和密码");
        emit stateChanged();
        return;
    }

    m_busy = true;
    m_status = QStringLiteral("正在注册…");
    emit stateChanged();
    m_client->registerAccount(email, password);
}

void AccountBridge::logout()
{
    if (!m_client)
        return;

    m_busy = false;
    m_devices.clear();
    emit devicesChanged();
    m_client->logout();
    m_status = QStringLiteral("已退出登录");
    emit stateChanged();
}

void AccountBridge::refreshDevices()
{
    if (!m_client || !m_client->loggedIn())
        return;
    m_client->fetchDevices();
}

QString AccountBridge::addressAt(int index) const
{
    if (index < 0 || index >= m_devices.size())
        return {};

    const QVariantMap device = m_devices.at(index).toMap();
    const QString ip = device.value(QStringLiteral("lastIp")).toString();
    if (ip.isEmpty())
        return {};

    // 端口以服务端记录为准；设备还没上报过端口时用本机配置的默认端口——
    // 两边跑的是同一个程序，默认端口一致，这样"填入"在首次登录后就可点。
    const int reported = device.value(QStringLiteral("lastPort")).toInt();
    const int port = reported > 0 ? reported : m_defaultPort;

    // IPv6 字面量要加方括号，否则 host:port 会被解析坏。
    if (ip.contains(QLatin1Char(':')) && !ip.startsWith(QLatin1Char('[')))
        return QStringLiteral("[%1]:%2").arg(ip).arg(port);
    return QStringLiteral("%1:%2").arg(ip).arg(port);
}

QString AccountBridge::nameAt(int index) const
{
    if (index < 0 || index >= m_devices.size())
        return {};
    return m_devices.at(index).toMap().value(QStringLiteral("name")).toString();
}

bool AccountBridge::isSelfAt(int index) const
{
    if (index < 0 || index >= m_devices.size())
        return false;
    return m_devices.at(index).toMap().value(QStringLiteral("isSelf")).toBool();
}
