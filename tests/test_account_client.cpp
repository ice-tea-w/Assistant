#include <QtTest>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "core/net/AccountClient.h"

/// AccountClient 的测试。
///
/// 默认只跑不依赖网络的用例（DPAPI 凭据、设备 ID）。
/// 真机用例需要两个环境变量，避免 CI/无服务器时误报：
///   ACCOUNT_TEST_SERVER=https://223.4.210.31:8443
///   ACCOUNT_TEST_CA=E:\Assistant\dist\account-ca\ca.crt
class AccountClientTest : public QObject
{
    Q_OBJECT

private slots:
    void tokenStoreRoundTrip();
    void tokenStoreRejectsGarbage();
    void deviceIdIsStable();
    void liveServerLogin();
};

void AccountClientTest::tokenStoreRoundTrip()
{
    QTemporaryDir dir;
    Account::TokenStore store(dir.filePath(QStringLiteral("account.bin")));

    Account::Session session;
    session.serverUrl = QStringLiteral("https://223.4.210.31:8443");
    session.email = QStringLiteral("alice@example.com");
    session.deviceId = QStringLiteral("0123456789abcdef0123456789abcdef");
    session.deviceName = QStringLiteral("PC");
    session.accessToken = QStringLiteral("access-token-value");
    session.refreshToken = QStringLiteral("refresh-token-value");
    session.accessExpiresAt = 100;
    session.refreshExpiresAt = 200;

    QVERIFY(store.save(session));
    QVERIFY(QFile::exists(store.path()));

    // 落盘必须是密文：DPAPI 的输出里不应出现原始 token。
    QFile raw(store.path());
    QVERIFY(raw.open(QIODevice::ReadOnly));
    const QByteArray cipher = raw.readAll();
    raw.close();
    QVERIFY(!cipher.contains("refresh-token-value"));
    QVERIFY(!cipher.contains("alice@example.com"));

    Account::Session loaded;
    QVERIFY(store.load(&loaded));
    QCOMPARE(loaded.email, session.email);
    QCOMPARE(loaded.refreshToken, session.refreshToken);
    QCOMPARE(loaded.refreshExpiresAt, session.refreshExpiresAt);

    store.clear();
    QVERIFY(!store.load(&loaded));
}

void AccountClientTest::tokenStoreRejectsGarbage()
{
    QTemporaryDir dir;
    Account::TokenStore store(dir.filePath(QStringLiteral("account.bin")));

    QFile file(store.path());
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("this is not a dpapi blob");
    file.close();

    Account::Session loaded;
    QVERIFY(!store.load(&loaded));
}

void AccountClientTest::deviceIdIsStable()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("device-id.txt"));

    const QString first = Account::Client::ensureDeviceId(path);
    const QString second = Account::Client::ensureDeviceId(path);

    QCOMPARE(first.size(), 32);
    QCOMPARE(first, second);
    QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{32}$")).match(first).hasMatch());
}

void AccountClientTest::liveServerLogin()
{
    const QString server = qEnvironmentVariable("ACCOUNT_TEST_SERVER");
    const QString caPath = qEnvironmentVariable("ACCOUNT_TEST_CA");
    if (server.isEmpty() || caPath.isEmpty())
        QSKIP("未设置 ACCOUNT_TEST_SERVER / ACCOUNT_TEST_CA，跳过真机用例");

    QFile ca(caPath);
    QVERIFY2(ca.open(QIODevice::ReadOnly), qPrintable(caPath));
    const QByteArray pem = ca.readAll();

    QTemporaryDir dir;
    Account::Client client;
    Account::TokenStore store(dir.filePath(QStringLiteral("account.bin")));
    client.setTokenStore(&store);
    QVERIFY(client.setCaCertificate(pem));
    client.setServerUrl(QUrl(server));

    const QString email = QStringLiteral("qt-test-%1@example.com")
                              .arg(QDateTime::currentMSecsSinceEpoch());
    const QString password = QStringLiteral("qt-test-password-2026");

    QSignalSpy succeeded(&client, &Account::Client::authSucceeded);
    QSignalSpy failed(&client, &Account::Client::authFailed);
    connect(&client, &Account::Client::authFailed, this,
            [](const QString &code, const QString &message) {
                qWarning().noquote() << "authFailed:" << code << message;
            });

    client.registerAccount(email, password);
    QTRY_VERIFY_WITH_TIMEOUT(succeeded.count() + failed.count() > 0, 20000);
    if (failed.count() > 0) {
        QFAIL(qPrintable(QStringLiteral("登录失败: %1 %2")
                             .arg(failed.first().at(0).toString(),
                                  failed.first().at(1).toString())));
    }
    QCOMPARE(succeeded.count(), 1);
    QVERIFY(client.loggedIn());
    QCOMPARE(client.email(), email);

    // 设备列表应包含本机
    QSignalSpy devices(&client, &Account::Client::devicesChanged);
    client.fetchDevices();
    QVERIFY2(devices.wait(15000), "获取设备列表超时");

    const QVariantList list = devices.takeFirst().at(0).toList();
    QCOMPARE(list.size(), 1);
    QVERIFY(list.first().toMap().value(QStringLiteral("isSelf")).toBool());

    // 新建一个 client，用同一份 store 恢复会话（模拟重启）
    Account::Client restored;
    restored.setTokenStore(&store);
    QVERIFY(restored.setCaCertificate(pem));
    restored.setServerUrl(QUrl(server));

    QSignalSpy sessionRestored(&restored, &Account::Client::sessionRestored);
    restored.restoreSession();
    QVERIFY2(sessionRestored.wait(15000), "会话恢复超时");
    QVERIFY(restored.loggedIn());
    QCOMPARE(restored.email(), email);
}

QTEST_GUILESS_MAIN(AccountClientTest)
#include "test_account_client.moc"
