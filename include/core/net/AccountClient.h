#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

#include <QtNetwork/QSslCertificate>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

namespace Account {

/// 服务器返回的一台设备。
struct Device
{
    QString id;
    QString name;
    QString platform;
    QString state;
    QString lastIp;
    int     lastPort = 0;
    qint64  lastSeen = 0;
    bool    isSelf = false;
};

/// 一次登录的全部状态。refreshToken 是唯一需要长期保存的凭据。
struct Session
{
    QString serverUrl;
    QString email;
    QString deviceId;
    QString deviceName;
    QString accessToken;
    QString refreshToken;
    qint64  accessExpiresAt = 0;
    qint64  refreshExpiresAt = 0;
};

/// 凭据落盘：DPAPI 加密，只绑定当前 Windows 用户。
///
/// 不存密码——密码只在登录请求里出现一次，之后全靠 refreshToken 续期。
class TokenStore
{
public:
    explicit TokenStore(QString path);

    bool save(const Session &session);
    bool load(Session *session) const;
    void clear() const;

    QString path() const { return m_path; }

private:
    QString m_path;
};

/// 账号服务的客户端：注册 / 登录 / 刷新 / 设备名册 / 地址上报。
///
/// 线程：全部在 GUI 线程，QNetworkAccessManager 异步驱动。
/// TLS：默认校验内置 CA；另有一层证书指纹兜底（Schannel 对自签链的处理
/// 不可靠，指纹命中时允许忽略链错误）。
class Client : public QObject
{
    Q_OBJECT

public:
    explicit Client(QObject *parent = nullptr);
    ~Client() override;

    void setServerUrl(const QUrl &url);
    QUrl serverUrl() const { return m_serverUrl; }

    /// 内置在 qrc 里的 CA 证书（PEM）。没有时返回空。
    static QByteArray bundledCaPem();
    /// 读 qrc 里的 PEM 并设为信任锚。返回 false 表示资源缺失或解析失败。
    bool useBundledCa();
    /// 直接注入 PEM（测试用，或在没有 qrc 的场合从文件读）。
    bool setCaCertificate(const QByteArray &pem);

    /// 额外的指纹兜底：小写十六进制的证书 DER SHA-256。
    void setPinnedFingerprint(const QString &sha256LowerHex);
    /// 当前服务器证书指纹（握手成功后才有值，调试/展示用）。
    QString lastPeerFingerprint() const { return m_lastPeerFingerprint; }

    void setTokenStore(TokenStore *store);
    TokenStore *tokenStore() const { return m_store; }

    bool loggedIn() const { return !m_session.accessToken.isEmpty(); }
    QString email() const { return m_session.email; }
    QString deviceId() const { return m_session.deviceId; }
    QString deviceName() const { return m_session.deviceName; }
    const Session &session() const { return m_session; }

    /// 读取（或首次生成）128 位设备标识，落盘为 32 位小写 hex。
    static QString ensureDeviceId(const QString &path);

    void login(const QString &email, const QString &password);
    void registerAccount(const QString &email, const QString &password);
    void logout();

    /// 用保存的 refreshToken 恢复会话。
    void restoreSession();

    /// 拉取同账号设备列表。
    void fetchDevices();
    /// 上报本机监听端口（IP 由服务端从 TCP 对端取，客户端改不了）。
    void reportAddress(int port);

signals:
    void authSucceeded();
    void authFailed(const QString &code, const QString &message);

    void devicesChanged(const QVariantList &devices);
    void devicesFailed(const QString &message);

    void sessionRestored();
    void sessionLost(const QString &reason);

    void networkError(const QString &message);

private:
    QNetworkRequest makeRequest(const QString &path) const;
    void handleAuthReply(QNetworkReply *reply, const QString &email);
    void ensureFreshToken(std::function<void(bool)> done);
    void refreshAccessToken(std::function<void(bool)> done);
    void getDevicesNow();
    void persist();
    void forget();

    QNetworkAccessManager *m_nam = nullptr;
    TokenStore            *m_store = nullptr;
    QUrl                   m_serverUrl;
    QList<QSslCertificate> m_caCerts;
    QString                m_pinnedFingerprint;
    QString                m_lastPeerFingerprint;
    Session                m_session;
};

} // namespace Account
