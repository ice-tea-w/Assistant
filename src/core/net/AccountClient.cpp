#include "core/net/AccountClient.h"
#include "core/net/Identity.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSslConfiguration>
#include <QSslError>
#include <QSslSocket>
#include <QSysInfo>

#include <windows.h>
#include <dpapi.h>

namespace Account {
namespace {

constexpr int kRequestTimeoutMs = 15000;
constexpr int kDeviceIdBytes = 16;
constexpr int kAccessSlackSeconds = 60;

QString randomHex(int bytes)
{
    QString out;
    out.reserve(bytes * 2);
    for (int i = 0; i < bytes; ++i) {
        const quint32 value = QRandomGenerator::system()->generate() & 0xFFu;
        out += QStringLiteral("%1").arg(value, 2, 16, QLatin1Char('0'));
    }
    return out;
}

// DPAPI: the ciphertext can only be decrypted by the same Windows user on the
// same machine (or domain profile). Stealing the file is not enough.
QByteArray protectData(const QByteArray &plain)
{
    DATA_BLOB in{};
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()));
    in.cbData = DWORD(plain.size());

    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Assistant account credential", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return {};
    }
    QByteArray cipher(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return cipher;
}

QByteArray unprotectData(const QByteArray &cipher)
{
    DATA_BLOB in{};
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(cipher.constData()));
    in.cbData = DWORD(cipher.size());

    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return {};
    }
    QByteArray plain(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return plain;
}

int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

QJsonObject readJson(QNetworkReply *reply)
{
    return QJsonDocument::fromJson(reply->readAll()).object();
}

QString errorCode(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject()
               .value(QStringLiteral("code")).toString();
}

QString errorMessage(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject()
               .value(QStringLiteral("message")).toString();
}

} // namespace

// ---------------------------------------------------------------- TokenStore

TokenStore::TokenStore(QString path)
    : m_path(std::move(path))
{
}

bool TokenStore::save(const Session &session)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("v"), 1);
    obj.insert(QStringLiteral("serverUrl"), session.serverUrl);
    obj.insert(QStringLiteral("email"), session.email);
    obj.insert(QStringLiteral("deviceId"), session.deviceId);
    obj.insert(QStringLiteral("deviceName"), session.deviceName);
    obj.insert(QStringLiteral("accessToken"), session.accessToken);
    obj.insert(QStringLiteral("refreshToken"), session.refreshToken);
    obj.insert(QStringLiteral("accessExpiresAt"), double(session.accessExpiresAt));
    obj.insert(QStringLiteral("refreshExpiresAt"), double(session.refreshExpiresAt));

    const QByteArray plain = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const QByteArray cipher = protectData(plain);
    if (cipher.isEmpty())
        return false;

    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(cipher);
    return file.commit();
}

bool TokenStore::load(Session *session) const
{
    if (!session)
        return false;

    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return false;

    const QByteArray plain = unprotectData(file.readAll());
    if (plain.isEmpty())
        return false;

    const QJsonObject obj = QJsonDocument::fromJson(plain).object();
    if (obj.isEmpty())
        return false;

    session->serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    session->email = obj.value(QStringLiteral("email")).toString();
    session->deviceId = obj.value(QStringLiteral("deviceId")).toString();
    session->deviceName = obj.value(QStringLiteral("deviceName")).toString();
    session->accessToken = obj.value(QStringLiteral("accessToken")).toString();
    session->refreshToken = obj.value(QStringLiteral("refreshToken")).toString();
    session->accessExpiresAt = qint64(obj.value(QStringLiteral("accessExpiresAt")).toDouble());
    session->refreshExpiresAt = qint64(obj.value(QStringLiteral("refreshExpiresAt")).toDouble());
    return !session->refreshToken.isEmpty();
}

void TokenStore::clear() const
{
    QFile::remove(m_path);
}

// ------------------------------------------------------------------- Client

Client::Client(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    m_session.deviceName = QSysInfo::machineHostName();
    if (m_session.deviceName.isEmpty())
        m_session.deviceName = QStringLiteral("Windows PC");

    connect(m_nam, &QNetworkAccessManager::sslErrors, this,
            [this](QNetworkReply *reply, const QList<QSslError> &) {
                const QSslCertificate peer = reply->sslConfiguration().peerCertificate();
                if (peer.isNull())
                    return;

                m_lastPeerFingerprint = Sync::Net::fingerprintOf(peer);
                // The bundled CA should already validate the chain. This is a
                // second gate: if Schannel refuses a self-signed chain anyway,
                // still accept it when the leaf matches the pinned digest.
                if (!m_pinnedFingerprint.isEmpty()
                    && m_lastPeerFingerprint.compare(m_pinnedFingerprint, Qt::CaseInsensitive) == 0) {
                    reply->ignoreSslErrors();
                }
            });
}

Client::~Client() = default;

void Client::setServerUrl(const QUrl &url)
{
    m_serverUrl = url;
    if (m_serverUrl.scheme().isEmpty())
        m_serverUrl.setScheme(QStringLiteral("https"));
    if (m_serverUrl.port() < 0)
        m_serverUrl.setPort(8443);
}

QByteArray Client::bundledCaPem()
{
    QFile file(QStringLiteral(":/certs/account-ca.crt"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool Client::useBundledCa()
{
    const QByteArray pem = bundledCaPem();
    if (pem.isEmpty())
        return false;
    return setCaCertificate(pem);
}

bool Client::setCaCertificate(const QByteArray &pem)
{
    const QList<QSslCertificate> certs = QSslCertificate::fromData(pem, QSsl::Pem);
    if (certs.isEmpty())
        return false;

    m_caCerts = certs;
    return true;
}

void Client::setPinnedFingerprint(const QString &sha256LowerHex)
{
    m_pinnedFingerprint = sha256LowerHex.trimmed();
}

void Client::setTokenStore(TokenStore *store)
{
    m_store = store;
    if (m_store && m_session.deviceId.isEmpty()) {
        // 设备标识跟凭据放在同一个目录，首次生成后固定不变。
        const QString dir = QFileInfo(m_store->path()).absolutePath();
        m_session.deviceId = ensureDeviceId(dir + QStringLiteral("/device-id.txt"));
    }
}

QString Client::ensureDeviceId(const QString &path)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QString id = QString::fromLatin1(file.readAll()).trimmed();
        if (id.size() == kDeviceIdBytes * 2)
            return id;
    }

    const QString id = randomHex(kDeviceIdBytes);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(id.toLatin1());
        out.commit();
    }
    return id;
}

QNetworkRequest Client::makeRequest(const QString &path) const
{
    QUrl url = m_serverUrl;
    url.setPath(path);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(kRequestTimeoutMs);

    QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
    ssl.setProtocol(QSsl::TlsV1_2OrLater);
    if (!m_caCerts.isEmpty()) {
        ssl.setCaCertificates(m_caCerts);
        ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
    } else {
        // No trust anchor configured: still connect (debug), but the caller is
        // expected to have pinned a fingerprint.
        ssl.setPeerVerifyMode(QSslSocket::QueryPeer);
    }
    request.setSslConfiguration(ssl);
    return request;
}

void Client::persist()
{
    if (!m_store)
        return;
    m_session.serverUrl = m_serverUrl.toString();
    m_session.deviceId = m_session.deviceId.isEmpty() ? QString() : m_session.deviceId;
    m_store->save(m_session);
}

void Client::forget()
{
    m_session = {};
    m_session.deviceName = QSysInfo::machineHostName();
    if (m_store)
        m_store->clear();
}

void Client::login(const QString &email, const QString &password)
{
    if (m_serverUrl.isEmpty()) {
        emit authFailed(QStringLiteral("NO_SERVER"), QStringLiteral("未配置账号服务器地址"));
        return;
    }
    if (m_session.deviceId.isEmpty())
        m_session.deviceId = randomHex(kDeviceIdBytes);

    QJsonObject body;
    body.insert(QStringLiteral("email"), email.trimmed());
    body.insert(QStringLiteral("password"), password);
    body.insert(QStringLiteral("deviceId"), m_session.deviceId);
    body.insert(QStringLiteral("deviceName"), m_session.deviceName);
    body.insert(QStringLiteral("platform"), QSysInfo::prettyProductName());

    QNetworkReply *reply = m_nam->post(makeRequest(QStringLiteral("/v1/auth/login")),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    handleAuthReply(reply, email.trimmed());
}

void Client::registerAccount(const QString &email, const QString &password)
{
    if (m_serverUrl.isEmpty()) {
        emit authFailed(QStringLiteral("NO_SERVER"), QStringLiteral("未配置账号服务器地址"));
        return;
    }
    if (m_session.deviceId.isEmpty())
        m_session.deviceId = randomHex(kDeviceIdBytes);

    QJsonObject body;
    body.insert(QStringLiteral("email"), email.trimmed());
    body.insert(QStringLiteral("password"), password);
    body.insert(QStringLiteral("deviceId"), m_session.deviceId);
    body.insert(QStringLiteral("deviceName"), m_session.deviceName);
    body.insert(QStringLiteral("platform"), QSysInfo::prettyProductName());

    QNetworkReply *reply = m_nam->post(makeRequest(QStringLiteral("/v1/auth/register")),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, reply, email, password] {
        reply->deleteLater();

        const int status = httpStatus(reply);
        const QJsonObject root = readJson(reply);

        if (status == 201) {
            // Registration returns only the userId; log in right away so the
            // user does not have to type the password twice.
            login(email, password);
            return;
        }
        if (status == 0) {
            emit authFailed(QStringLiteral("NETWORK"), reply->errorString());
            return;
        }
        emit authFailed(errorCode(root).isEmpty() ? QStringLiteral("REGISTER_FAILED") : errorCode(root),
                        errorMessage(root).isEmpty() ? QStringLiteral("注册失败") : errorMessage(root));
    });
}

void Client::handleAuthReply(QNetworkReply *reply, const QString &email)
{
    connect(reply, &QNetworkReply::finished, this, [this, reply, email] {
        reply->deleteLater();

        const int status = httpStatus(reply);
        const QJsonObject root = readJson(reply);

        if (status == 0) {
            emit authFailed(QStringLiteral("NETWORK"), reply->errorString());
            return;
        }
        if (status < 200 || status >= 300) {
            emit authFailed(errorCode(root).isEmpty() ? QStringLiteral("AUTH_FAILED") : errorCode(root),
                            errorMessage(root).isEmpty() ? QStringLiteral("登录失败") : errorMessage(root));
            return;
        }

        m_session.email = email;
        m_session.accessToken = root.value(QStringLiteral("accessToken")).toString();
        m_session.refreshToken = root.value(QStringLiteral("refreshToken")).toString();
        m_session.accessExpiresAt = qint64(root.value(QStringLiteral("accessExpiresAt")).toDouble());
        m_session.refreshExpiresAt = qint64(root.value(QStringLiteral("refreshExpiresAt")).toDouble());
        persist();

        emit authSucceeded();
    });
}

void Client::restoreSession()
{
    if (!m_store)
        return;

    Session saved;
    if (!m_store->load(&saved))
        return; // 没有保存过登录：静默，不打扰 UI

    m_session = saved;
    if (!m_serverUrl.isEmpty())
        m_session.serverUrl = m_serverUrl.toString();

    refreshAccessToken([this](bool ok) {
        if (ok) {
            emit sessionRestored();
            return;
        }
        forget();
        emit sessionLost(QStringLiteral("登录已过期，请重新登录"));
    });
}

void Client::refreshAccessToken(std::function<void(bool)> done)
{
    if (m_session.refreshToken.isEmpty()) {
        done(false);
        return;
    }

    QJsonObject body;
    body.insert(QStringLiteral("refreshToken"), m_session.refreshToken);

    QNetworkReply *reply = m_nam->post(makeRequest(QStringLiteral("/v1/auth/refresh")),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(done)] {
        reply->deleteLater();

        const int status = httpStatus(reply);
        if (status < 200 || status >= 300) {
            done(false);
            return;
        }

        const QJsonObject root = readJson(reply);
        m_session.accessToken = root.value(QStringLiteral("accessToken")).toString();
        m_session.refreshToken = root.value(QStringLiteral("refreshToken")).toString();
        m_session.accessExpiresAt = qint64(root.value(QStringLiteral("accessExpiresAt")).toDouble());
        m_session.refreshExpiresAt = qint64(root.value(QStringLiteral("refreshExpiresAt")).toDouble());
        persist();
        done(!m_session.accessToken.isEmpty());
    });
}

void Client::ensureFreshToken(std::function<void(bool)> done)
{
    if (m_session.accessToken.isEmpty()) {
        done(false);
        return;
    }

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_session.accessExpiresAt - now > kAccessSlackSeconds) {
        done(true);
        return;
    }
    refreshAccessToken(std::move(done));
}

void Client::fetchDevices()
{
    ensureFreshToken([this](bool ok) {
        if (!ok) {
            emit devicesFailed(QStringLiteral("登录已失效，请重新登录"));
            return;
        }
        getDevicesNow();
    });
}

void Client::getDevicesNow()
{
    QNetworkRequest request = makeRequest(QStringLiteral("/v1/devices"));
    request.setRawHeader("Authorization", "Bearer " + m_session.accessToken.toUtf8());

    QNetworkReply *reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();

        const int status = httpStatus(reply);
        const QJsonObject root = readJson(reply);

        if (status == 401) {
            forget();
            emit devicesFailed(QStringLiteral("登录已失效，请重新登录"));
            return;
        }
        if (status < 200 || status >= 300) {
            emit devicesFailed(errorMessage(root).isEmpty()
                                   ? QStringLiteral("获取设备列表失败")
                                   : errorMessage(root));
            return;
        }

        QVariantList devices;
        const QJsonArray array = root.value(QStringLiteral("devices")).toArray();
        devices.reserve(array.size());
        for (const QJsonValue &value : array) {
            const QJsonObject obj = value.toObject();
            QVariantMap item;
            item.insert(QStringLiteral("id"), obj.value(QStringLiteral("id")).toString());
            item.insert(QStringLiteral("name"), obj.value(QStringLiteral("name")).toString());
            item.insert(QStringLiteral("platform"), obj.value(QStringLiteral("platform")).toString());
            item.insert(QStringLiteral("state"), obj.value(QStringLiteral("state")).toString());
            item.insert(QStringLiteral("lastIp"), obj.value(QStringLiteral("lastIp")).toString());
            item.insert(QStringLiteral("lastPort"), obj.value(QStringLiteral("lastPort")).toInt());
            item.insert(QStringLiteral("lastSeen"), double(obj.value(QStringLiteral("lastSeen")).toDouble()));
            item.insert(QStringLiteral("isSelf"), obj.value(QStringLiteral("isSelf")).toBool());
            devices.append(item);
        }
        emit devicesChanged(devices);
    });
}

void Client::reportAddress(int port)
{
    if (port <= 0 || port > 65535)
        return;

    ensureFreshToken([this, port](bool ok) {
        if (!ok)
            return;

        QNetworkRequest request = makeRequest(QStringLiteral("/v1/devices/self/addr"));
        request.setRawHeader("Authorization", "Bearer " + m_session.accessToken.toUtf8());

        QJsonObject body;
        body.insert(QStringLiteral("host"), m_serverUrl.host());
        body.insert(QStringLiteral("port"), port);

        QNetworkReply *reply = m_nam->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
    });
}

void Client::logout()
{
    if (!m_session.accessToken.isEmpty()) {
        QNetworkRequest request = makeRequest(QStringLiteral("/v1/auth/logout"));
        request.setRawHeader("Authorization", "Bearer " + m_session.accessToken.toUtf8());
        QNetworkReply *reply = m_nam->post(request, QByteArray());
        connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
    }

    forget();
    emit sessionLost(QStringLiteral("已退出登录"));
}

} // namespace Account
