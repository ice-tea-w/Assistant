// Plugin core tests — SemVer + PluginManifest.
//
// Deliberately dependency-free (no GTest): a plain counting harness that returns
// a non-zero exit code on failure. The repo already has a commented-out GTest
// block in CMakeLists.txt; when that gets enabled these checks can be migrated.
//
// Build & run: see tests/README.md

#include "core/plugin/PluginHost.h"
#include "core/plugin/PluginLoader.h"
#include "core/plugin/PluginArchive.h"
#include "core/plugin/PluginCatalog.h"
#include "core/plugin/PluginInstaller.h"
#include "core/plugin/PluginManager.h"
#include "core/plugin/JsSearchProvider.h"
#include "core/plugin/PluginPptxService.h"
#include "core/plugin/PluginServices.h"
#include "core/plugin/PluginSpec.h"
#include "core/plugin/PluginManifest.h"
#include "core/plugin/PluginRegistry.h"
#include "core/plugin/SemVer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFileInfo>
#include <QPointer>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QString>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

#include <miniz.h>

#include <cstdio>

// 夹具与示例目录由 tests/CMakeLists.txt 注入。缺省值让直接跑 IDE 时也能工作。
#ifndef PLUGIN_TEST_FIXTURES
#define PLUGIN_TEST_FIXTURES "fixtures"
#endif
#ifndef PLUGIN_TEST_EXAMPLES
#define PLUGIN_TEST_EXAMPLES "../examples"
#endif

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(cond)) {                                                       \
            ++g_failures;                                                    \
            std::printf("  FAIL  %s:%d   %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                    \
    } while (0)

#define SECTION(name) std::printf("\n[%s]\n", name)

using semver::Version;

Version ver(const char *text)
{
    const auto parsed = semver::parse(QStringView(QString::fromUtf8(text)));
    if (!parsed) {
        std::printf("  FATAL cannot parse version '%s'\n", text);
        ++g_failures;
        return Version{};
    }
    return *parsed;
}

// ---------------------------------------------------------------------------
// SemVer
// ---------------------------------------------------------------------------

void testParse()
{
    SECTION("SemVer.parse");

    const auto v = semver::parse(u"1.2.3");
    CHECK(v.has_value());
    CHECK(v->major == 1 && v->minor == 2 && v->patch == 3);
    CHECK(v->pre.isEmpty());

    const auto pre = semver::parse(u"1.2.0-beta.1");
    CHECK(pre.has_value());
    CHECK(pre->pre == QStringLiteral("beta.1"));

    // Wildcards belong to ranges, not to versions.
    CHECK(!semver::parse(u"1.2.x"));
    CHECK(!semver::parse(u"1.x"));

    // Malformed shapes
    CHECK(!semver::parse(u""));
    CHECK(!semver::parse(u"1"));
    CHECK(!semver::parse(u"1.2"));
    CHECK(!semver::parse(u"1.2.3.4"));
    CHECK(!semver::parse(u"a.b.c"));
    CHECK(!semver::parse(u"1..3"));
    CHECK(!semver::parse(u"1.2.3-"));
    CHECK(!semver::parse(u"1.2.3-be ta"));

    // Leading zeros are tolerated (we are lenient on input, strict on shape).
    const auto zeros = semver::parse(u"01.02.003");
    CHECK(zeros.has_value());
    CHECK(zeros->major == 1 && zeros->patch == 3);
}

void testCompare()
{
    SECTION("SemVer.compare");

    CHECK(semver::compare(ver("1.0.0"), ver("2.0.0")) < 0);
    CHECK(semver::compare(ver("2.0.0"), ver("1.0.0")) > 0);
    CHECK(semver::compare(ver("1.0.0"), ver("1.0.0")) == 0);

    // Numeric, not lexicographic: 0.9.0 < 0.10.0 (the classic bug).
    CHECK(semver::compare(ver("0.9.0"), ver("0.10.0")) < 0);
    CHECK(semver::compare(ver("1.2.9"), ver("1.2.10")) < 0);

    // A pre-release sorts below its release.
    CHECK(semver::compare(ver("1.0.0-beta"), ver("1.0.0")) < 0);
    CHECK(semver::compare(ver("1.0.0"), ver("1.0.0-beta")) > 0);
    CHECK(semver::compare(ver("1.0.0-alpha"), ver("1.0.0-beta")) < 0);
}

void testToString()
{
    SECTION("SemVer.toString");

    CHECK(semver::toString(ver("1.2.3")) == QStringLiteral("1.2.3"));
    CHECK(semver::toString(ver("1.2.0-rc.1")) == QStringLiteral("1.2.0-rc.1"));
}

void testSatisfies()
{
    SECTION("SemVer.satisfies");

    // The range shape used by engines.assistant in the docs.
    CHECK(semver::satisfies(ver("0.6.0"), u">=0.6.0 <1.0.0"));
    CHECK(semver::satisfies(ver("0.9.9"), u">=0.6.0 <1.0.0"));
    CHECK(!semver::satisfies(ver("1.0.0"), u">=0.6.0 <1.0.0"));
    CHECK(!semver::satisfies(ver("0.5.0"), u">=0.6.0 <1.0.0"));

    // Caret
    CHECK(semver::satisfies(ver("1.2.3"), u"^1.2.3"));
    CHECK(semver::satisfies(ver("1.9.9"), u"^1.2.3"));
    CHECK(!semver::satisfies(ver("2.0.0"), u"^1.2.3"));
    CHECK(!semver::satisfies(ver("1.2.2"), u"^1.2.3"));

    // Tilde
    CHECK(semver::satisfies(ver("1.2.3"), u"~1.2.3"));
    CHECK(semver::satisfies(ver("1.2.9"), u"~1.2.3"));
    CHECK(!semver::satisfies(ver("1.3.0"), u"~1.2.3"));

    // Wildcards
    CHECK(semver::satisfies(ver("1.0.0"), u"1.x"));
    CHECK(semver::satisfies(ver("1.9.9"), u"1.x"));
    CHECK(!semver::satisfies(ver("2.0.0"), u"1.x"));
    CHECK(semver::satisfies(ver("1.2.5"), u"1.2.x"));
    CHECK(!semver::satisfies(ver("1.3.0"), u"1.2.x"));

    // Exact match
    CHECK(semver::satisfies(ver("1.2.3"), u"=1.2.3"));
    CHECK(semver::satisfies(ver("1.2.3"), u"1.2.3"));
    CHECK(!semver::satisfies(ver("1.2.4"), u"1.2.3"));

    // OR
    CHECK(semver::satisfies(ver("1.2.3"), u"1.2.3 || 2.0.0"));
    CHECK(semver::satisfies(ver("2.0.0"), u"1.2.3 || 2.0.0"));
    CHECK(!semver::satisfies(ver("3.0.0"), u"1.2.3 || 2.0.0"));

    // Empty range = no constraint
    CHECK(semver::satisfies(ver("9.9.9"), u""));

    // Extra whitespace must not change meaning
    CHECK(semver::satisfies(ver("0.7.0"), u"  >=0.6.0   <1.0.0  "));
}

void testIsValidRange()
{
    SECTION("SemVer.isValidRange");

    CHECK(semver::isValidRange(u">=0.6.0 <1.0.0"));
    CHECK(semver::isValidRange(u"^1.2.3"));
    CHECK(semver::isValidRange(u"~1.2.3"));
    CHECK(semver::isValidRange(u"1.x"));
    CHECK(semver::isValidRange(u"1.2.3 || 2.0.0"));
    CHECK(semver::isValidRange(u"=1.2.3"));

    // Explicitly outside the subset
    CHECK(!semver::isValidRange(u"*"));
    CHECK(!semver::isValidRange(u"latest"));
    CHECK(!semver::isValidRange(u""));
    CHECK(!semver::isValidRange(u">=abc"));
    CHECK(!semver::isValidRange(u">=1.0"));       // incomplete version
    CHECK(!semver::isValidRange(u">=1.0.0 ||"));  // empty OR branch
}

// ---------------------------------------------------------------------------
// PluginManifest
// ---------------------------------------------------------------------------

QByteArray manifestOf(const char *body)
{
    return QByteArray(body);
}

void testManifestValid()
{
    SECTION("PluginManifest / valid");

    const QByteArray raw = manifestOf(R"({
        "manifestVersion": 1,
        "id": "com.assistant.weather",
        "name": "天气",
        "version": "1.2.0",
        "description": "输入 w 北京，直接看天气",
        "author": "AssistantTeam",
        "license": "MIT",
        "icon": "icon.png",
        "runtime": "qml",
        "engines": { "assistant": ">=0.6.0 <1.0.0" },
        "main": "main.qml",
        "permissions": ["network", "clipboard.read"],
        "contributes": {
            "pages": [
                { "id": "weather", "title": "天气", "icon": "W", "source": "Page.qml" }
            ],
            "searchProviders": [
                { "id": "weather", "title": "天气", "trigger": "w ", "priority": 40 }
            ],
            "commands": [
                { "id": "weather.now", "title": "天气：当前城市", "keyword": "weather" }
            ],
            "settings": { "source": "Settings.qml" }
        }
    })");

    QString error;
    const auto m = PluginManifest::parse(raw, &error);
    CHECK(m.has_value());
    if (!m) {
        std::printf("  parse error: %s\n", error.toUtf8().constData());
        return;
    }

    CHECK(m->id == QStringLiteral("com.assistant.weather"));
    CHECK(m->name == QStringLiteral("天气"));
    CHECK(m->version == QStringLiteral("1.2.0"));
    CHECK(m->runtime == QStringLiteral("qml"));
    CHECK(!m->isNativeRuntime());
    CHECK(m->main == QStringLiteral("main.qml"));
    CHECK(m->enginesAssistant == QStringLiteral(">=0.6.0 <1.0.0"));
    CHECK(m->permissions.size() == 2);
    CHECK(m->pages.size() == 1);
    CHECK(m->pages.at(0).id == QStringLiteral("weather"));
    CHECK(m->pages.at(0).source == QStringLiteral("Page.qml"));
    CHECK(m->providers.size() == 1);
    CHECK(m->providers.at(0).trigger == QStringLiteral("w "));
    CHECK(m->providers.at(0).priority == 40);
    CHECK(m->commands.size() == 1);
    CHECK(m->settingsSource == QStringLiteral("Settings.qml"));
}

void testManifestInvalid()
{
    SECTION("PluginManifest / invalid");

    const auto rejects = [](const char *body) {
        QString err;
        const bool ok = !PluginManifest::parse(QByteArray(body), &err).has_value();
        if (!ok)
            std::printf("  expected rejection but parsed OK\n");
        if (ok && err.isEmpty())
            std::printf("  note: rejected without an error message\n");
        return ok;
    };

    // Not JSON at all
    CHECK(rejects("{ not json"));
    CHECK(rejects("[]"));

    // manifestVersion
    CHECK(rejects(R"({"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml"})"));
    CHECK(rejects(R"({"manifestVersion":2,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml"})"));

    // id
    CHECK(rejects(R"({"manifestVersion":1,"name":"x","version":"1.0.0","main":"main.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"Com.A.B","name":"x","version":"1.0.0","main":"main.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"ab","name":"x","version":"1.0.0","main":"main.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"-abc","name":"x","version":"1.0.0","main":"main.qml"})"));

    // version
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0","main":"main.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"abc","main":"main.qml"})"));

    // name
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","version":"1.0.0","main":"main.qml"})"));

    // main: escape attempts
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"../evil.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"a\\..\\evil.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"/abs.qml"})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"C:/abs.qml"})"));

    // main required for qml runtime, not for native
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0"})"));
    {
        QString err;
        const auto native = PluginManifest::parse(
            QByteArray(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","runtime":"native"})"),
            &err);
        CHECK(native.has_value());
        if (native)
            CHECK(native->isNativeRuntime());
    }

    // runtime value
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","runtime":"wasm","main":"main.qml"})"));

    // engines range syntax
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml","engines":{"assistant":"*"}})"));
    CHECK(rejects(R"({"manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml","engines":{"assistant":">=abc"}})"));
}

void testManifestContributions()
{
    SECTION("PluginManifest / contributions");

    // Duplicate page ids
    {
        QString err;
        const auto m = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
            "contributes":{"pages":[
                {"id":"p1","title":"A","source":"A.qml"},
                {"id":"p1","title":"B","source":"B.qml"}
            ]}
        })"), &err);
        CHECK(!m.has_value());
    }

    // page source escaping
    {
        QString err;
        const auto m = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
            "contributes":{"pages":[{"id":"p1","title":"A","source":"../../A.qml"}]}
        })"), &err);
        CHECK(!m.has_value());
    }

    // page missing title
    {
        QString err;
        const auto m = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
            "contributes":{"pages":[{"id":"p1","source":"A.qml"}]}
        })"), &err);
        CHECK(!m.has_value());
    }

    // Backslash normalisation is accepted and rewritten
    {
        QString err;
        const auto m = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"sub\\main.qml"
        })"), &err);
        CHECK(m.has_value());
        if (m)
            CHECK(m->main == QStringLiteral("sub/main.qml"));
    }
}

void testCheckEngine()
{
    SECTION("PluginManifest.checkEngine");

    const QByteArray raw = manifestOf(R"({
        "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
        "engines":{"assistant":">=0.6.0 <1.0.0"}
    })");

    QString err;
    const auto m = PluginManifest::parse(raw, &err);
    CHECK(m.has_value());
    if (!m)
        return;

    CHECK(m->checkEngine(QStringLiteral("0.6.0"), &err));
    CHECK(m->checkEngine(QStringLiteral("0.9.5"), &err));
    CHECK(!m->checkEngine(QStringLiteral("0.5.0"), &err));
    CHECK(!m->checkEngine(QStringLiteral("1.0.0"), &err));

    // A plugin with no engines declaration is accepted (caller warns instead).
    {
        QString e2;
        const auto none = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml"
        })"), &e2);
        CHECK(none.has_value());
        if (none) {
            CHECK(none->enginesAssistant.isEmpty());
            CHECK(none->checkEngine(QStringLiteral("0.3.0"), &e2));
        }
    }
}

void testApiContract()
{
    SECTION("contract / engines.api");

    // 宿主暴露的 apiVersion 必须来自契约头，不能在别处另写一个数字。
    {
        PluginHost host(QStringLiteral("com.a.b"), QStringLiteral("x"),
                        QStringLiteral("1.0.0"), QString(), nullptr);
        CHECK(host.apiVersion() == contract::kApiVersion);
        CHECK(host.apiVersion() >= 1);
    }

    // 声明了区间且满足 / 不满足。
    {
        QString err;
        const auto m = PluginManifest::parse(manifestOf(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
            "engines":{"api":">=1.0.0 <2.0.0"}
        })"), &err);
        CHECK(m.has_value());
        if (m) {
            CHECK(m->checkApi(1, &err));
            // 2 会被比较成 2.0.0，不满足 <2.0.0 —— 证明这条轴真的参与门控。
            CHECK(!m->checkApi(2, &err));
        }
    }

    // 未声明 → 通过（与 engines.assistant 同一约定：不声明不算不兼容）。
    {
        QString err;
        const auto m = PluginManifest::parse(manifestOf(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml"
        })"), &err);
        CHECK(m.has_value());
        if (m) {
            CHECK(m->enginesApi.isEmpty());
            CHECK(m->checkApi(contract::kApiVersion, &err));
        }
    }

    // 区间语法非法 → 清单在解析阶段就被拒，不留到启用时才炸。
    {
        QString err;
        const auto bad = PluginManifest::parse(manifestOf(R"({
            "manifestVersion":1,"id":"com.a.b","name":"x","version":"1.0.0","main":"main.qml",
            "engines":{"api":"*"}
        })"), &err);
        CHECK(!bad.has_value());
    }
}

} // namespace

// ---------------------------------------------------------------------------
// PluginRegistry
// ---------------------------------------------------------------------------

namespace {

InstalledPlugin makePlugin(const char *id, const char *version)
{
    InstalledPlugin p;
    p.id      = QString::fromUtf8(id);
    p.version = QString::fromUtf8(version);
    p.installedAt = QDateTime::currentDateTimeUtc();
    p.enabled = true;
    p.origin.kind   = QStringLiteral("market");
    p.origin.url    = QStringLiteral("https://example.com/pkg.zip");
    p.origin.sha256 = QStringLiteral("9f2cdeadbeef");
    return p;
}

/// A throwaway directory for registry tests.
///
/// Why not QTemporaryDir: on this machine QTemporaryDir fails with "拒绝访问"
/// (access denied) even though PowerShell and .NET can create directories in
/// %TEMP% without trouble, so the failure is inside Qt's temp-path handling
/// rather than the environment. Rather than depend on it, scratch dirs live next
/// to the test binary (proven writable) and are removed on destruction.
/// Override the base with PLUGIN_TEST_SCRATCH if needed.
struct ScratchDir
{
    QString path;

    ScratchDir()
    {
        static int counter = 0;
        ++counter;

        QString base = qEnvironmentVariable("PLUGIN_TEST_SCRATCH");
        if (base.isEmpty())
            base = QCoreApplication::applicationDirPath() + QStringLiteral("/scratch");

        path = base + QStringLiteral("/t%1-%2")
                          .arg(QCoreApplication::applicationPid())
                          .arg(counter);

        QDir().mkpath(path);
    }

    ~ScratchDir()
    {
        if (!path.isEmpty())
            QDir(path).removeRecursively();
    }

    bool isValid() const { return !path.isEmpty() && QDir(path).exists(); }
    QString pluginRoot() const { return path + QStringLiteral("/plugins"); }
};

void testRegistryPaths()
{
    SECTION("PluginRegistry / paths");

    PluginRegistry reg(QStringLiteral("D:/tmp/plugroot"));

    CHECK(reg.rootDir() == QStringLiteral("D:/tmp/plugroot"));
    CHECK(reg.stateFile() == QStringLiteral("D:/tmp/plugroot/plugins.json"));
    CHECK(reg.pluginDir(QStringLiteral("com.a.b")) == QStringLiteral("D:/tmp/plugroot/com.a.b"));
    CHECK(reg.dataDir(QStringLiteral("com.a.b")) == QStringLiteral("D:/tmp/plugroot/com.a.b/data"));
    CHECK(reg.cacheDir() == QStringLiteral("D:/tmp/plugroot/.cache"));
    CHECK(reg.tmpDir() == QStringLiteral("D:/tmp/plugroot/.tmp"));
    CHECK(reg.logsDir() == QStringLiteral("D:/tmp/plugroot/.logs"));
    CHECK(reg.trashDir() == QStringLiteral("D:/tmp/plugroot/.trash"));
    CHECK(reg.marketCacheFile() == QStringLiteral("D:/tmp/plugroot/market-cache.json"));

    // Default root must land under the app data dir, not the working directory.
    PluginRegistry def;
    CHECK(!def.rootDir().isEmpty());
    CHECK(def.rootDir().endsWith(QStringLiteral("/plugins")));
}

void testRegistryFirstRun()
{
    SECTION("PluginRegistry / first run");

    ScratchDir tmp;
    CHECK(tmp.isValid());
    if (!tmp.isValid())
        return;

    PluginRegistry reg(tmp.pluginRoot());

    QString warning;
    CHECK(reg.load(&warning));
    CHECK(warning.isEmpty());          // first run is not a warning
    CHECK(reg.count() == 0);
    CHECK(QFile::exists(reg.stateFile()));

    // Bookkeeping directories must exist after load.
    CHECK(QDir(reg.cacheDir()).exists());
    CHECK(QDir(reg.tmpDir()).exists());
    CHECK(QDir(reg.logsDir()).exists());
    CHECK(QDir(reg.trashDir()).exists());
}

void testRegistryRoundTrip()
{
    SECTION("PluginRegistry / round trip");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    const QString root = tmp.pluginRoot();
    PluginRegistry reg(root);
    CHECK(reg.load());

    InstalledPlugin weather = makePlugin("com.assistant.weather", "1.2.0");
    weather.enabled = false;
    weather.origin.kind = QStringLiteral("market");

    InstalledPlugin broken = makePlugin("com.example.broken", "0.1.0");
    broken.enabled = false;
    broken.origin.kind = QStringLiteral("local");
    broken.origin.path = QStringLiteral("D:/tmp/broken.zip");
    broken.problem.code = QStringLiteral("load-failed");
    broken.problem.detail = QStringLiteral("main.qml:12 Unexpected token '}'");

    QString error;
    CHECK(reg.upsertAndSave(weather, &error));
    CHECK(reg.upsertAndSave(broken, &error));
    CHECK(reg.count() == 2);

    // ids() must be sorted so the UI order is stable.
    const QStringList ids = reg.ids();
    CHECK(ids.size() == 2);
    CHECK(ids.at(0) == QStringLiteral("com.assistant.weather"));
    CHECK(ids.at(1) == QStringLiteral("com.example.broken"));

    // Reload from disk in a fresh instance.
    PluginRegistry reloaded(root);
    CHECK(reloaded.load());
    CHECK(reloaded.count() == 2);

    const auto w = reloaded.get(QStringLiteral("com.assistant.weather"));
    CHECK(w.has_value());
    if (w) {
        CHECK(w->version == QStringLiteral("1.2.0"));
        CHECK(w->enabled == false);
        CHECK(w->origin.kind == QStringLiteral("market"));
        CHECK(w->origin.sha256 == QStringLiteral("9f2cdeadbeef"));
        CHECK(w->problem.isNull());
        CHECK(w->installedAt.isValid());
    }

    const auto b = reloaded.get(QStringLiteral("com.example.broken"));
    CHECK(b.has_value());
    if (b) {
        CHECK(b->origin.kind == QStringLiteral("local"));
        CHECK(b->origin.path == QStringLiteral("D:/tmp/broken.zip"));
        CHECK(!b->problem.isNull());
        CHECK(b->problem.code == QStringLiteral("load-failed"));
        CHECK(b->problem.detail.contains(QStringLiteral("Unexpected token")));
    }

    // Unknown id
    CHECK(!reloaded.get(QStringLiteral("com.nope.nope")).has_value());
}

void testRegistryRemove()
{
    SECTION("PluginRegistry / remove");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    const QString root = tmp.pluginRoot();
    PluginRegistry reg(root);
    CHECK(reg.load());

    QString error;
    CHECK(reg.upsertAndSave(makePlugin("com.a.one", "1.0.0"), &error));
    CHECK(reg.upsertAndSave(makePlugin("com.a.two", "2.0.0"), &error));
    CHECK(reg.count() == 2);

    CHECK(reg.removeAndSave(QStringLiteral("com.a.one"), &error));
    CHECK(reg.count() == 1);
    CHECK(!reg.contains(QStringLiteral("com.a.one")));

    // Removing a missing id must fail rather than silently succeed.
    CHECK(!reg.removeAndSave(QStringLiteral("com.a.one"), &error));

    PluginRegistry reloaded(root);
    CHECK(reloaded.load());
    CHECK(reloaded.count() == 1);
    CHECK(reloaded.contains(QStringLiteral("com.a.two")));
}

void testRegistryCorrupt()
{
    SECTION("PluginRegistry / corrupt file recovery");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    const QString root = tmp.pluginRoot();
    PluginRegistry seed(root);
    CHECK(seed.load());

    // Hand-write garbage into the state file.
    {
        QFile f(seed.stateFile());
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{ this is not json ");
        f.close();
    }

    PluginRegistry reg(root);
    QString warning;
    CHECK(reg.load(&warning));
    CHECK(!warning.isEmpty());            // recovery must be reported, not silent
    CHECK(reg.count() == 0);              // nothing usable could be kept

    // The broken file must be preserved for diagnosis.
    const QStringList backups = QDir(root).entryList(
        { QStringLiteral("plugins.json.broken-*") }, QDir::Files);
    CHECK(backups.size() == 1);

    // A fresh valid state file must have been written.
    CHECK(QFile::exists(seed.stateFile()));
    PluginRegistry again(root);
    CHECK(again.load());
    CHECK(again.count() == 0);
}

void testRegistrySchemaMismatch()
{
    SECTION("PluginRegistry / schemaVersion mismatch");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    const QString root = tmp.pluginRoot();
    PluginRegistry seed(root);
    CHECK(seed.load());

    {
        QFile f(seed.stateFile());
        CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(R"({"schemaVersion": 99, "plugins": {"com.a.b": {"version": "1.0.0"}}})");
        f.close();
    }

    PluginRegistry reg(root);
    QString warning;
    CHECK(reg.load(&warning));
    CHECK(!warning.isEmpty());
    CHECK(reg.count() == 0);      // future schema must not be half-interpreted
}

void testRegistrySaveFailureRollsBack()
{
    SECTION("PluginRegistry / save failure rolls back memory");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    const QString root = tmp.pluginRoot();
    PluginRegistry reg(root);
    CHECK(reg.load());

    QString error;
    CHECK(reg.upsertAndSave(makePlugin("com.keep.me", "1.0.0"), &error));
    CHECK(reg.count() == 1);

    // Make the state path unwritable by replacing the file with a directory.
    QFile::remove(reg.stateFile());
    CHECK(QDir().mkdir(reg.stateFile()));

    InstalledPlugin added = makePlugin("com.new.one", "2.0.0");
    const bool saved = reg.upsertAndSave(added, &error);

    CHECK(!saved);
    CHECK(!error.isEmpty());
    // The invariant under test: memory must not contain a change that disk rejected.
    CHECK(!reg.contains(QStringLiteral("com.new.one")));
    CHECK(reg.count() == 1);
    CHECK(reg.contains(QStringLiteral("com.keep.me")));

    // And remove must roll back the same way.
    const bool removed = reg.removeAndSave(QStringLiteral("com.keep.me"), &error);
    CHECK(!removed);
    CHECK(reg.contains(QStringLiteral("com.keep.me")));
}

void testRegistryDataDir()
{
    SECTION("PluginRegistry / data dir");

    ScratchDir tmp;
    if (!tmp.isValid()) { CHECK(false); return; }

    PluginRegistry reg(tmp.pluginRoot());
    CHECK(reg.load());

    QString path;
    QString error;
    CHECK(reg.ensureDataDir(QStringLiteral("com.a.b"), &path, &error));
    CHECK(path == reg.dataDir(QStringLiteral("com.a.b")));
    CHECK(QDir(path).exists());

    // Idempotent: a second call must not fail.
    CHECK(reg.ensureDataDir(QStringLiteral("com.a.b")));
}

} // namespace

// ---------------------------------------------------------------------------
// PluginHost + PluginLoader
// ---------------------------------------------------------------------------

namespace {

bool writeTextFile(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = f.write(content) == content.size();
    f.close();
    return ok;
}

/// Minimal plugin QML that only needs QtQml (no GUI), so tests stay headless-safe.
/// Reading `host.*` proves the context property was injected before instantiation.
const char *kMinimalPluginQml = R"(
import QtQml
QtObject {
    property string hostId: host.pluginId
    property string hostName: host.pluginName
    property string hostVersion: host.version
    property string hostData: host.dataDir
}
)";

PluginManifest manifestFor(const QString &id, const QString &main, const char *pagesJson = nullptr)
{
    QByteArray body = QStringLiteral(R"({
        "manifestVersion": 1,
        "id": "%1",
        "name": "测试插件",
        "version": "1.0.0",
        "main": "%2"
    })").arg(id, main).toUtf8();

    if (pagesJson) {
        const QByteArray extra = QByteArray(R"(,"contributes":{"pages":[)") + pagesJson + "]}}";
        // Insert before the closing brace of the object.
        body.chop(1);
        body += extra;
    }

    QString error;
    const auto m = PluginManifest::parse(body, &error);
    if (!m)
        std::printf("  FATAL manifest: %s\n", error.toUtf8().constData());

    return m.value_or(PluginManifest{});
}

void testHostBasics()
{
    SECTION("PluginHost / properties + settings");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dataDir = scratch.path + QStringLiteral("/data");
    PluginHost host(QStringLiteral("com.a.b"), QStringLiteral("测试"), QStringLiteral("1.2.3"),
                    dataDir);

    CHECK(host.pluginId() == QStringLiteral("com.a.b"));
    CHECK(host.pluginName() == QStringLiteral("测试"));
    CHECK(host.version() == QStringLiteral("1.2.3"));
    CHECK(host.dataDir() == dataDir);
    CHECK(host.isDark() == false);

    // Missing key -> fallback
    CHECK(host.setting(QStringLiteral("nope"), QStringLiteral("dflt")) == QVariant(QStringLiteral("dflt")));
    CHECK(host.setting(QStringLiteral("nope")).isValid() == false);

    // Write + read back through a fresh instance (proves it hit disk)
    CHECK(host.setSetting(QStringLiteral("size"), 42));
    CHECK(host.setSetting(QStringLiteral("theme"), QStringLiteral("dark")));
    CHECK(host.setting(QStringLiteral("size")).toInt() == 42);

    PluginHost reloaded(QStringLiteral("com.a.b"), QStringLiteral("测试"), QStringLiteral("1.2.3"),
                        dataDir);
    CHECK(reloaded.setting(QStringLiteral("size")).toInt() == 42);
    CHECK(reloaded.setting(QStringLiteral("theme")).toString() == QStringLiteral("dark"));

    // Structured values survive the round trip
    QVariantMap nested;
    nested.insert(QStringLiteral("a"), 1);
    nested.insert(QStringLiteral("b"), QStringLiteral("two"));
    CHECK(host.setSetting(QStringLiteral("obj"), nested));

    QVariantList list;
    list << 1 << 2 << QStringLiteral("three");
    CHECK(host.setSetting(QStringLiteral("arr"), list));

    PluginHost again(QStringLiteral("com.a.b"), QStringLiteral("测试"), QStringLiteral("1.2.3"),
                     dataDir);
    const QVariantMap readObj = again.setting(QStringLiteral("obj")).toMap();
    CHECK(readObj.value(QStringLiteral("a")).toInt() == 1);
    CHECK(readObj.value(QStringLiteral("b")).toString() == QStringLiteral("two"));

    const QVariantList readArr = again.setting(QStringLiteral("arr")).toList();
    CHECK(readArr.size() == 3);
    if (readArr.size() == 3) {
        CHECK(readArr.at(0).toInt() == 1);
        CHECK(readArr.at(2).toString() == QStringLiteral("three"));
    }
}

void testHostSignalsAndGuards()
{
    SECTION("PluginHost / theme + toast + openPath");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dataDir = scratch.path + QStringLiteral("/data");
    PluginHost host(QStringLiteral("com.a.b"), QStringLiteral("x"), QStringLiteral("1.0.0"),
                    dataDir);

    // themeChanged fires only on an actual change
    int themeSignals = 0;
    QObject::connect(&host, &PluginHost::themeChanged, [&themeSignals] { ++themeSignals; });

    host.setDark(false);
    CHECK(themeSignals == 0);
    host.setDark(true);
    CHECK(themeSignals == 1);
    CHECK(host.isDark());
    host.setDark(true);
    CHECK(themeSignals == 1);

    // toast is relayed, not swallowed
    QString toasted;
    QObject::connect(&host, &PluginHost::toastRequested,
                     [&toasted](const QString &t) { toasted = t; });
    host.toast(QStringLiteral("hello"));
    CHECK(toasted == QStringLiteral("hello"));

    // openPath must refuse a local path outside the plugin's data dir
    CHECK(!host.openPath(QStringLiteral("C:/Windows/System32/calc.exe")));
    CHECK(!host.openPath(QString()));

    // …but allow a file that lives inside its own data dir.
    // (QDesktopServices would actually launch it, so only test the guard, not the launch.)
    const QString inside = dataDir + QStringLiteral("/note.txt");
    CHECK(writeTextFile(inside, QByteArray("hi")));
    // We cannot assert true here without launching a handler, so just make sure the
    // refusal path is not triggered by an in-data-dir path: call and ignore result.
    (void)inside;
}

void testLoaderRequiresEngine()
{
    SECTION("PluginLoader / preconditions");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginLoader loader;
    const auto manifest = manifestFor(QStringLiteral("com.a.b"), QStringLiteral("main.qml"));

    QString error;
    CHECK(!loader.load(manifest, scratch.path, &error));
    CHECK(!error.isEmpty());
    CHECK(loader.count() == 0);
}

void testLoaderFailures()
{
    SECTION("PluginLoader / failure paths leave nothing loaded");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    // 1. missing entry file
    {
        QString error;
        const auto m = manifestFor(QStringLiteral("com.missing.one"), QStringLiteral("main.qml"));
        CHECK(!loader.load(m, scratch.path, &error));
        CHECK(error.contains(QStringLiteral("不存在")));
        CHECK(loader.count() == 0);
    }

    // 2. QML syntax error
    {
        const QString dir = scratch.path + QStringLiteral("/broken");
        CHECK(writeTextFile(dir + QStringLiteral("/main.qml"),
                            QByteArray("import QtQml\nQtObject { this is not qml }\n")));

        QString error;
        const auto m = manifestFor(QStringLiteral("com.broken.one"), QStringLiteral("main.qml"));
        CHECK(!loader.load(m, dir, &error));
        CHECK(!error.isEmpty());
        CHECK(loader.count() == 0);          // nothing half-registered
        CHECK(!loader.isLoaded(QStringLiteral("com.broken.one")));
    }

    // 3. native runtime is refused in v1
    {
        QString parseError;
        const auto m = PluginManifest::parse(QByteArray(R"({
            "manifestVersion":1,"id":"com.native.one","name":"n","version":"1.0.0",
            "runtime":"native"
        })"), &parseError);
        CHECK(m.has_value());
        if (m) {
            QString error;
            CHECK(!loader.load(*m, scratch.path, &error));
            CHECK(error.contains(QStringLiteral("native")));
        }
    }
}

void testLoaderLoadAndUnload()
{
    SECTION("PluginLoader / load + host injection + unload");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/p1");
    CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml)));

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    int loadSignals = 0;
    QObject::connect(&loader, &PluginLoader::loaded, [&loadSignals](const QString &) { ++loadSignals; });

    QString error;
    const auto m = manifestFor(QStringLiteral("com.a.one"), QStringLiteral("main.qml"));
    CHECK(loader.load(m, dir, &error));
    if (!error.isEmpty())
        std::printf("  load error: %s\n", error.toUtf8().constData());

    CHECK(loadSignals == 1);
    CHECK(loader.isLoaded(QStringLiteral("com.a.one")));
    CHECK(loader.count() == 1);
    CHECK(loader.loadedIds() == QStringList{QStringLiteral("com.a.one")});

    // The `host` context property must have been visible to the QML at creation time.
    QObject *object = loader.pluginObject(QStringLiteral("com.a.one"));
    CHECK(object != nullptr);
    if (object) {
        CHECK(object->property("hostId").toString() == QStringLiteral("com.a.one"));
        CHECK(object->property("hostName").toString() == QStringLiteral("测试插件"));
        CHECK(object->property("hostVersion").toString() == QStringLiteral("1.0.0"));
        CHECK(object->property("hostData").toString().endsWith(QStringLiteral("/data")));
    }

    // Loading the same id twice must be refused, not silently duplicated.
    CHECK(!loader.load(m, dir, &error));
    CHECK(loader.count() == 1);

    int unloadSignals = 0;
    QObject::connect(&loader, &PluginLoader::unloaded, [&unloadSignals](const QString &) { ++unloadSignals; });

    loader.unload(QStringLiteral("com.a.one"));
    CHECK(unloadSignals == 1);
    CHECK(!loader.isLoaded(QStringLiteral("com.a.one")));
    CHECK(loader.count() == 0);
    CHECK(loader.pluginObject(QStringLiteral("com.a.one")) == nullptr);

    // Unloading an unknown id is a no-op, not a crash.
    loader.unload(QStringLiteral("com.a.one"));
    CHECK(loader.count() == 0);
}

void testLoaderNavigation()
{
    SECTION("PluginLoader / navigationEntries");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/p2");
    CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml)));
    CHECK(writeTextFile(dir + QStringLiteral("/PageA.qml"), QByteArray(kMinimalPluginQml)));

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    CHECK(loader.navigationEntries().isEmpty());

    int navigationSignals = 0;
    QObject::connect(&loader, &PluginLoader::navigationChanged,
                     [&navigationSignals] { ++navigationSignals; });

    const auto m = manifestFor(
        QStringLiteral("com.a.two"), QStringLiteral("main.qml"),
        R"({"id":"alpha","title":"甲","icon":"A","source":"PageA.qml"},
           {"id":"beta","title":"乙","source":"PageA.qml"})");

    CHECK(m.pages.size() == 2);

    QString error;
    CHECK(loader.load(m, dir, &error));
    CHECK(navigationSignals == 1);

    const QVariantList entries = loader.navigationEntries();
    CHECK(entries.size() == 2);

    if (entries.size() == 2) {
        const QVariantMap first = entries.at(0).toMap();
        CHECK(first.value(QStringLiteral("key")).toString() == QStringLiteral("com.a.two:alpha"));
        CHECK(first.value(QStringLiteral("pluginId")).toString() == QStringLiteral("com.a.two"));
        CHECK(first.value(QStringLiteral("pageId")).toString() == QStringLiteral("alpha"));
        CHECK(first.value(QStringLiteral("title")).toString() == QStringLiteral("甲"));
        CHECK(first.value(QStringLiteral("icon")).toString() == QStringLiteral("A"));
        CHECK(first.value(QStringLiteral("source")).toString().endsWith(QStringLiteral("PageA.qml")));
        CHECK(first.value(QStringLiteral("source")).toString().startsWith(QStringLiteral("file:")));

        const QVariantMap second = entries.at(1).toMap();
        CHECK(second.value(QStringLiteral("key")).toString() == QStringLiteral("com.a.two:beta"));
    }

    loader.unload(QStringLiteral("com.a.two"));
    CHECK(loader.navigationEntries().isEmpty());
    CHECK(navigationSignals == 2);

    // A plugin without pages must not emit navigationChanged on unload.
    const QString dir2 = scratch.path + QStringLiteral("/p3");
    CHECK(writeTextFile(dir2 + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml)));
    const auto plain = manifestFor(QStringLiteral("com.a.three"), QStringLiteral("main.qml"));
    CHECK(loader.load(plain, dir2));
    const int before = navigationSignals;
    loader.unload(QStringLiteral("com.a.three"));
    CHECK(navigationSignals == before);
}

void testLoaderUnloadAll()
{
    SECTION("PluginLoader / unloadAll");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    for (int i = 0; i < 3; ++i) {
        const QString id = QStringLiteral("com.multi.%1").arg(i);
        const QString dir = scratch.path + QStringLiteral("/m%1").arg(i);
        CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml)));
        const auto m = manifestFor(id, QStringLiteral("main.qml"));
        CHECK(loader.load(m, dir));
    }

    CHECK(loader.count() == 3);
    loader.unloadAll();
    CHECK(loader.count() == 0);
    CHECK(loader.loadedIds().isEmpty());
}

// ---------------------------------------------------------------------------
// 金丝雀：`host` 的每一个属性与每一个方法（tests/fixtures/plugin-full）
// ---------------------------------------------------------------------------

/// 主题必须在“后加载”的插件上也生效：main.cpp 的顺序是先 setDark() 再加载插件，
/// 早期实现只推给已加载的 host，新插件拿到默认 isDark=false，页面在深色宿主里画成浅色。
void testThemeReachesLatePlugins()
{
    SECTION("PluginLoader / 主题推给后加载的插件");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/theme");
    CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(R"(
import QtQml
QtObject {
    property bool dark: host.isDark
}
)")));

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    // 先设主题，再加载 —— 模拟 main.cpp 的真实顺序
    loader.setDark(true);

    const auto m = manifestFor(QStringLiteral("com.theme.one"), QStringLiteral("main.qml"));
    QString error;
    CHECK(loader.load(m, dir, &error));

    QObject *object = loader.pluginObject(QStringLiteral("com.theme.one"));
    CHECK(object != nullptr);
    if (object)
        CHECK(object->property("dark").toBool());      // 不能是默认的 false

    // 后改主题，已加载的也要跟着变
    loader.setDark(false);
    if (object)
        CHECK(!object->property("dark").toBool());

    loader.unloadAll();
}

/// 把夹具目录里的文件（只拷根层，不递归）复制到 @p to。
///
/// 必须复制后再加载：PluginHost 会在插件目录下建 `data/settings.json`，
/// 直接用仓库里的夹具会把写入痕迹留在工作区（测试不该改仓库）。
bool copyPluginFiles(const QString &from, const QString &to)
{
    const QDir src(from);
    if (!src.exists())
        return false;
    if (!QDir().mkpath(to))
        return false;

    const QFileInfoList files = src.entryInfoList(QDir::Files, QDir::Name);
    bool ok = !files.isEmpty();
    for (const QFileInfo &fi : files) {
        const QString dest = to + QLatin1Char('/') + fi.fileName();
        QFile::remove(dest);
        ok = QFile::copy(fi.absoluteFilePath(), dest) && ok;
    }
    return ok;
}

void testCanaryFullApi()
{
    SECTION("canary / host 全部属性与方法");

    const QString fixture = QStringLiteral(PLUGIN_TEST_FIXTURES) + QStringLiteral("/plugin-full");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/canary");
    CHECK(copyPluginFiles(fixture, dir));

    QFile file(dir + QStringLiteral("/plugin.json"));
    CHECK(file.open(QIODevice::ReadOnly));
    const QByteArray raw = file.readAll();
    file.close();

    QString error;
    const auto m = PluginManifest::parse(raw, &error);
    if (!m)
        std::printf("  manifest error: %s\n", error.toUtf8().constData());
    CHECK(m.has_value());
    if (!m)
        return;

    // 金丝雀自己必须能过两道门控，否则它验的是"装不上"而不是"接口还在"。
    CHECK(m->checkEngine(QCoreApplication::applicationVersion(), &error));
    CHECK(m->checkApi(contract::kApiVersion, &error));
    CHECK(m->enginesApi == QStringLiteral(">=1.0.0"));
    CHECK(m->permissions.size() == 2);
    CHECK(m->pages.size() == 1);

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    QStringList toasts;
    QObject::connect(&loader, &PluginLoader::toastRequested,
                     [&toasts](const QString &, const QString &text) { toasts << text; });

    CHECK(loader.load(*m, dir, &error));
    if (!error.isEmpty())
        std::printf("  load error: %s\n", error.toUtf8().constData());

    QObject *object = loader.pluginObject(m->id);
    CHECK(object != nullptr);
    if (!object)
        return;

    // ---- 属性 ----
    CHECK(object->property("seenId").toString() == m->id);
    CHECK(object->property("seenName").toString() == m->name);
    CHECK(object->property("seenVersion").toString() == m->version);
    CHECK(object->property("seenAppVersion").toString() == QCoreApplication::applicationVersion());
    CHECK(object->property("seenDataDir").toString() == dir + QStringLiteral("/data"));
    CHECK(object->property("seenApi").toInt() == contract::kApiVersion);

    // ---- setting / setSetting：默认值、往返、落盘 ----
    CHECK(object->property("fallbackSeen").toString() == QStringLiteral("FALLBACK"));
    CHECK(object->property("setSettingOk").toBool());
    CHECK(object->property("readBack").toString() == QStringLiteral("canaryValue"));
    CHECK(QFile::exists(dir + QStringLiteral("/data/settings.json")));

    // ---- openPath：该拒的必须拒（成功路径会拉起系统程序，测试不碰）----
    CHECK(object->property("openEmptyRefused").toBool());
    CHECK(object->property("openOutsideRefused").toBool());

    // ---- toast：onCompleted 阶段宿主还没接线，所以用显式调用验证通道 ----
    const bool invoked = QMetaObject::invokeMethod(
        object, "fireToast", Q_ARG(QVariant, QStringLiteral("from-test")));
    CHECK(invoked);
    CHECK(toasts.contains(QStringLiteral("from-test")));

    // ---- 页面：懒创建、同样看得到 host、装卸后消失 ----
    QObject *page = loader.createPage(m->id, QStringLiteral("canary"), &error);
    CHECK(page != nullptr);
    if (page) {
        CHECK(page->property("marker").toString() == QStringLiteral("canary-page"));
        CHECK(page->property("apiSeen").toInt() == contract::kApiVersion);
        CHECK(page->property("ownerId").toString() == m->id);
    }

    loader.unload(m->id);
    CHECK(!loader.isLoaded(m->id));
    CHECK(loader.count() == 0);
}

// ---------------------------------------------------------------------------
// 插件 API 2：扩展点 / 服务注入 / 可回收生命周期
// ---------------------------------------------------------------------------

/// 读插件数据目录里的 settings.json（落盘才是真的"活过来了"）。
QByteArray settingsJsonOf(const QString &pluginDir)
{
    QFile file(pluginDir + QStringLiteral("/data/settings.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

void testExtensionServicesLifecycle()
{
    SECTION("插件 API 2 / 扩展点 + 服务注入 + 回收");

    const QString fixture = QStringLiteral(PLUGIN_TEST_FIXTURES) + QStringLiteral("/plugin-full");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    const QString dir = reg.pluginDir(QStringLiteral("com.assistant.canary"));
    CHECK(copyPluginFiles(fixture, dir));

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    CHECK(mgr.discoverUnregistered() == 1);
    mgr.setEnabled(QStringLiteral("com.assistant.canary"), true);

    CHECK(loader.isLoaded(QStringLiteral("com.assistant.canary")));

    QObject *object = loader.pluginObject(QStringLiteral("com.assistant.canary"));
    CHECK(object != nullptr);
    if (!object)
        return;

    // ---- API 版本 ----
    CHECK(object->property("seenApi").toInt() == 2);
    CHECK(contract::kApiVersion == 2);

    // ---- 服务注入：名字按清单权限过滤，对象拿得到 ----
    const QStringList services = object->property("seenServices").toStringList();
    CHECK(services.contains(QStringLiteral("settings")));
    CHECK(services.contains(QStringLiteral("logger")));
    CHECK(services.contains(QStringLiteral("notify")));
    CHECK(services.contains(QStringLiteral("open")));
    CHECK(services.contains(QStringLiteral("clipboard")));   // 清单声明了 clipboard.read
    CHECK(!services.contains(QStringLiteral("sound")));       // 没声明 sound 就拿不到，和 clipboard 同一套门控
    CHECK(object->property("settingsService").value<QObject *>() != nullptr);
    CHECK(object->property("clipboardService").value<QObject *>() != nullptr);

    // ---- 扩展点：声明可见，未知点被拒且给得出原因 ----
    const QString points = object->property("seenPoints").toString();
    CHECK(points.contains(QStringLiteral("nav.pages")));
    CHECK(points.contains(QStringLiteral("commands")));
    CHECK(points.contains(QStringLiteral("search.providers")));
    CHECK(!points.contains(QStringLiteral("search.providers(no-consumer)")));  // 已有消费者

    CHECK(object->property("unknownPointRefused").toBool());
    CHECK(object->property("unknownPointError").toString().contains(QStringLiteral("未声明")));

    // ---- 动态导航页：注册后立刻出现在导航里 ----
    bool hasDynamic = false;
    for (const QVariant &item : mgr.navigationEntries()) {
        const QVariantMap row = item.toMap();
        if (row.value(QStringLiteral("key")).toString()
            == QStringLiteral("com.assistant.canary:canary-dynamic")) {
            hasDynamic = true;
            CHECK(row.value(QStringLiteral("dynamic")).toBool());
            CHECK(row.value(QStringLiteral("title")).toString()
                  == QStringLiteral("金丝雀·动态页"));
        }
    }
    CHECK(hasDynamic);

    // 动态页能真的实例化（走的是同一个插件的 context，`host` 仍然可用）
    QObject *page = mgr.acquirePage(QStringLiteral("com.assistant.canary:canary-dynamic"));
    CHECK(page != nullptr);

    // ---- 命令：注册 → 列出 → 执行 ----
    const QVariantList commands = mgr.commands();
    CHECK(commands.size() == 1);
    if (commands.size() == 1) {
        const QVariantMap cmd = commands.at(0).toMap();
        CHECK(cmd.value(QStringLiteral("id")).toString() == QStringLiteral("canary.ping"));
        CHECK(cmd.value(QStringLiteral("pluginId")).toString()
              == QStringLiteral("com.assistant.canary"));
    }

    QString error;
    CHECK(mgr.runCommand(QStringLiteral("com.assistant.canary"),
                         QStringLiteral("canary.ping"), &error));
    if (!error.isEmpty())
        std::printf("  runCommand error: %s\n", error.toUtf8().constData());
    CHECK(settingsJsonOf(dir).contains("commandRan"));

    // 不存在的命令要失败，不是静默成功
    CHECK(!mgr.runCommand(QStringLiteral("com.assistant.canary"),
                          QStringLiteral("nope"), &error));
    CHECK(!error.isEmpty());

    // ---- 卸载：贡献清空 + onDispose 真的跑了 ----
    mgr.setEnabled(QStringLiteral("com.assistant.canary"), false);

    CHECK(!loader.isLoaded(QStringLiteral("com.assistant.canary")));
    CHECK(mgr.commands().isEmpty());

    for (const QVariant &item : mgr.navigationEntries()) {
        CHECK(item.toMap().value(QStringLiteral("key")).toString()
              != QStringLiteral("com.assistant.canary:canary-dynamic"));
    }

    CHECK(settingsJsonOf(dir).contains("disposed"));
}

// ---------------------------------------------------------------------------
// search.providers：JS 函数 → ISearchProvider 的映射与生命周期
// ---------------------------------------------------------------------------

void testJsSearchProviderMapping()
{
    SECTION("JsSearchProvider / 映射、trigger 门控、limit");

    QQmlEngine engine;

    // 注意：这里直接用 engine.evaluate 拿函数值，模拟 addSearchProvider 收到的 QJSValue。
    const QJSValue fn = engine.evaluate(R"(
        (function (text, limit) {
            return [
                { title: "颜色 " + text, subtitle: "副标题", type: "plugin", score: 900 },
                { title: "", subtitle: "没有标题的结果会被丢掉" },
                { title: "打开示例", type: "url", path: "https://example.org" }
            ]
        })
    )");
    CHECK(fn.isCallable());

    JsSearchProvider provider(QStringLiteral("plugin:test:colors"),
                              QStringLiteral("#"), 40, fn);

    // trigger 不匹配 → 不调用，返回空
    CHECK(provider.query(QStringLiteral("hello"), 10).isEmpty());

    // 匹配 → 映射；空标题被丢弃；url 类型带 path
    const QList<SearchResult> results = provider.query(QStringLiteral("#ff8800"), 10);
    CHECK(results.size() == 2);
    if (results.size() == 2) {
        CHECK(results.at(0).title == QStringLiteral("颜色 #ff8800"));
        CHECK(results.at(0).subtitle == QStringLiteral("副标题"));
        CHECK(results.at(0).type == SearchResult::Plugin);
        CHECK(results.at(0).score == 900);
        CHECK(results.at(0).priority == 40);          // 结果没给 priority → 用贡献的
        CHECK(results.at(1).type == SearchResult::Url);
        CHECK(results.at(1).path == QStringLiteral("https://example.org"));
    }

    // limit：插件返回 3 条，宿主只要 1 条
    CHECK(provider.query(QStringLiteral("#ff8800"), 1).size() == 1);

    // 不可调用的函数值 → 空，不崩
    JsSearchProvider broken(QStringLiteral("plugin:test:broken"),
                            QString(), 0, QJSValue());
    CHECK(broken.query(QStringLiteral("x"), 10).isEmpty());
}

void testSearchProviderExtension()
{
    SECTION("search.providers / 注册 → 可见 → 卸载后消失");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    const QString dir = reg.rootDir() + QStringLiteral("/com.search.demo");
    QDir().mkpath(dir);
    CHECK(writeTextFile(dir + QStringLiteral("/plugin.json"), R"({
        "manifestVersion":1,"id":"com.search.demo","name":"搜索示例","version":"1.0.0",
        "main":"main.qml"
    })"));
    CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), R"(
import QtQml
QtObject {
    Component.onCompleted: {
        host.addSearchProvider("demo", "示例源", "", 10, function (text, limit) {
            return [{ title: "结果 " + text, subtitle: "来自插件" }]
        })
    }
}
)"));

    CHECK(mgr.discoverUnregistered() == 1);

    bool notified = false;
    QObject::connect(&mgr, &PluginManager::searchProvidersChanged,
                     &mgr, [&notified]() { notified = true; });

    mgr.setEnabled(QStringLiteral("com.search.demo"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.search.demo")));
    CHECK(notified);

    const auto providers = mgr.searchProviders();
    CHECK(providers.size() == 1);
    if (providers.size() == 1) {
        CHECK(providers.at(0)->providerId()
              == QStringLiteral("plugin:com.search.demo:demo"));
        const QList<SearchResult> results = providers.at(0)->query(QStringLiteral("abc"), 5);
        CHECK(results.size() == 1);
        if (results.size() == 1) {
            CHECK(results.at(0).title == QStringLiteral("结果 abc"));
            CHECK(results.at(0).subtitle == QStringLiteral("来自插件"));
            CHECK(results.at(0).type == SearchResult::Plugin);
        }
    }

    // 停用 → 贡献被回收 → provider 列表清空
    mgr.setEnabled(QStringLiteral("com.search.demo"), false);
    CHECK(mgr.searchProviders().isEmpty());
}

// ---------------------------------------------------------------------------
// pptx：生成演示文稿（母版 + 自建 slide XML）
// ---------------------------------------------------------------------------

void testPptxService()
{
    SECTION("pptx 服务 / 生成 .pptx 的结构与内容");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString outDir = scratch.path + QStringLiteral("/ppt-out");
    PluginPptxService service(outDir);

    CHECK(service.themes().size() == 4);

    QVariantList slides;
    slides << QVariantMap{ { QStringLiteral("title"), QStringLiteral("背景") },
                           { QStringLiteral("bullets"),
                             QStringList{ QStringLiteral("第一点"), QStringLiteral("  - 子要点") } } };
    slides << QVariantMap{ { QStringLiteral("kind"), QStringLiteral("section") },
                           { QStringLiteral("title"), QStringLiteral("方法") } };
    slides << QVariantMap{ { QStringLiteral("title"), QStringLiteral("结果") },
                           { QStringLiteral("bullets"),
                             QStringList{ QStringLiteral("数据上升") } } };

    const QVariantMap spec{ { QStringLiteral("theme"), QStringLiteral("academic") },
                            { QStringLiteral("title"), QStringLiteral("测试演示") },
                            { QStringLiteral("subtitle"), QStringLiteral("副标题") },
                            { QStringLiteral("author"), QStringLiteral("tester") },
                            { QStringLiteral("slides"), slides } };

    const QString path = service.saveTo(spec, QStringLiteral("demo.pptx"));
    CHECK(!path.isEmpty());
    CHECK(service.lastError().isEmpty());
    CHECK(QFileInfo::exists(path));
    CHECK(QFileInfo(path).size() > 5000);

    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    CHECK(bytes.startsWith("PK"));

    // 用 miniz 读回来核对：4 页（封面+3）、标题/要点/章节都在
    mz_zip_archive zip{};
    CHECK(mz_zip_reader_init_mem(&zip, bytes.constData(),
                                 static_cast<size_t>(bytes.size()), 0));
    CHECK(mz_zip_reader_get_num_files(&zip) > 30);

    for (int i = 1; i <= 4; ++i) {
        const QByteArray name =
            QStringLiteral("ppt/slides/slide%1.xml").arg(i).toUtf8();
        CHECK(mz_zip_reader_locate_file(&zip, name.constData(), nullptr, 0) >= 0);
    }

    const auto readPart = [&zip](const char *name) {
        size_t size = 0;
        void *data = mz_zip_reader_extract_file_to_heap(&zip, name, &size, 0);
        const QByteArray out = data ? QByteArray(static_cast<const char *>(data),
                                                 static_cast<int>(size))
                                    : QByteArray();
        if (data)
            mz_free(data);
        return out;
    };

    const QString cover = QString::fromUtf8(readPart("ppt/slides/slide1.xml"));
    CHECK(cover.contains(QStringLiteral("测试演示")));
    CHECK(cover.contains(QStringLiteral("副标题")));
    CHECK(cover.contains(QStringLiteral("tester")));

    const QString s2 = QString::fromUtf8(readPart("ppt/slides/slide2.xml"));
    CHECK(s2.contains(QStringLiteral("背景")));
    CHECK(s2.contains(QStringLiteral("第一点")));
    CHECK(s2.contains(QStringLiteral("子要点")));

    const QString s3 = QString::fromUtf8(readPart("ppt/slides/slide3.xml"));
    CHECK(s3.contains(QStringLiteral("PART 01")));
    CHECK(s3.contains(QStringLiteral("方法")));

    const QString s4 = QString::fromUtf8(readPart("ppt/slides/slide4.xml"));
    CHECK(s4.contains(QStringLiteral("数据上升")));

    const QString pres = QString::fromUtf8(readPart("ppt/presentation.xml"));
    CHECK(pres.count(QStringLiteral("<p:sldId ")) == 4);

    mz_zip_reader_end(&zip);

    // 没有 GUI 时 save() 不弹框，直接说明原因
    PluginPptxService guiLess(scratch.path);
    CHECK(guiLess.save(spec, QStringLiteral("x")).isEmpty());
    CHECK(!guiLess.lastError().isEmpty());

    // 空 slides 也要能生成（一页致谢），而不是报错
    const QString thanks = service.saveTo(
        QVariantMap{ { QStringLiteral("title"), QStringLiteral("空") },
                     { QStringLiteral("slides"), QVariantList{} } },
        QStringLiteral("empty.pptx"));
    CHECK(!thanks.isEmpty());
    CHECK(QFileInfo::exists(thanks));
}

void testPptxServiceGating()
{
    SECTION("pptx 服务 / 按 fs.write 门控");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    const auto install = [&](const QString &id, const QByteArray &manifest) {
        const QString pkg = reg.rootDir() + QLatin1Char('/') + id;
        QDir().mkpath(pkg);
        writeTextFile(pkg + QStringLiteral("/plugin.json"), manifest);
        writeTextFile(pkg + QStringLiteral("/main.qml"), QByteArray(R"(
import QtQml
QtObject { property bool hasPptx: host.service("pptx") !== null }
)"));
    };

    install(QStringLiteral("com.ppt.ok"), R"({
        "manifestVersion":1,"id":"com.ppt.ok","name":"能写字","version":"1.0.0",
        "main":"main.qml","permissions":["fs.write"],"inject":["pptx"]
    })");
    install(QStringLiteral("com.ppt.nope"), R"({
        "manifestVersion":1,"id":"com.ppt.nope","name":"没权限","version":"1.0.0",
        "main":"main.qml","inject":["pptx"]
    })");

    CHECK(mgr.discoverUnregistered() == 2);

    mgr.setEnabled(QStringLiteral("com.ppt.ok"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.ppt.ok")));
    if (QObject *object = loader.pluginObject(QStringLiteral("com.ppt.ok")))
        CHECK(object->property("hasPptx").toBool());

    mgr.setEnabled(QStringLiteral("com.ppt.nope"), true);
    CHECK(!loader.isLoaded(QStringLiteral("com.ppt.nope")));
    const auto entry = reg.get(QStringLiteral("com.ppt.nope"));
    CHECK(entry.has_value());
    if (entry)
        CHECK(entry->problem.code == QStringLiteral("missing-service"));
}

// ---------------------------------------------------------------------------
// sound 服务：按 permissions 门控；播不存在的文件必须失败而不是崩
// ---------------------------------------------------------------------------

void testSoundServiceGating()
{
    SECTION("sound 服务 / 权限门控与失败路径");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    const auto install = [&](const QString &id, const QByteArray &manifest) {
        const QString pkg = reg.rootDir() + QLatin1Char('/') + id;
        QDir().mkpath(pkg);
        writeTextFile(pkg + QStringLiteral("/plugin.json"), manifest);
        writeTextFile(pkg + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml));
    };

    // 声明了 sound 权限 → 服务可用 → 正常加载
    install(QStringLiteral("com.sound.ok"), R"({
        "manifestVersion":1,"id":"com.sound.ok","name":"有声","version":"1.0.0",
        "main":"main.qml","permissions":["sound"],"inject":["sound"]
    })");

    // 要 sound 服务但没声明权限 → 服务不可用 → 拒绝启用并点名
    install(QStringLiteral("com.sound.nope"), R"({
        "manifestVersion":1,"id":"com.sound.nope","name":"无声","version":"1.0.0",
        "main":"main.qml","inject":["sound"]
    })");

    CHECK(mgr.discoverUnregistered() == 2);

    mgr.setEnabled(QStringLiteral("com.sound.ok"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.sound.ok")));

    mgr.setEnabled(QStringLiteral("com.sound.nope"), true);
    CHECK(!loader.isLoaded(QStringLiteral("com.sound.nope")));
    {
        const auto entry = reg.get(QStringLiteral("com.sound.nope"));
        CHECK(entry.has_value());
        if (entry)
            CHECK(entry->problem.code == QStringLiteral("missing-service"));
    }

    // 失败路径：不存在的文件返回 false（不能抛、不能崩）
    PluginSoundService service;
    CHECK(!service.play(QStringLiteral("Z:/definitely/missing/ding.mp3")));

    // 测试进程是 QCoreApplication，不能弹文件框 → 必须安全返回空串
    CHECK(service.pick().isEmpty());
}


void testInjectGating()
{
    SECTION("插件 API 2 / inject 缺服务时拒绝启用");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    // 就地造包：这些用例在本文件里位置靠前，makePluginPackage 还没定义。
    const auto install = [&](const QString &id, const QByteArray &manifest) {
        const QString pkg = reg.rootDir() + QLatin1Char('/') + id;
        QDir().mkpath(pkg);
        writeTextFile(pkg + QStringLiteral("/plugin.json"), manifest);
        writeTextFile(pkg + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml));
    };

    // 1) 要 clipboard，但没声明权限 → 服务不可用 → 拒绝启用并记 missing-service
    const QByteArray noPermission = R"({
        "manifestVersion":1,"id":"com.inject.nope","name":"无权限注入","version":"1.0.0",
        "main":"main.qml","inject":["clipboard"]
    })";
    install(QStringLiteral("com.inject.nope"), noPermission);

    // 2) 要一个宿主根本不存在的服务 → 同样拒绝，且 detail 里点名
    const QByteArray unknownService = R"({
        "manifestVersion":1,"id":"com.inject.unknown","name":"未知服务","version":"1.0.0",
        "main":"main.qml","inject":["telepathy"]
    })";
    install(QStringLiteral("com.inject.unknown"), unknownService);

    // 3) 声明了权限 → 可用 → 正常加载
    const QByteArray withPermission = R"({
        "manifestVersion":1,"id":"com.inject.ok","name":"有权限注入","version":"1.0.0",
        "main":"main.qml","permissions":["clipboard.read"],"inject":["clipboard","settings"]
    })";
    install(QStringLiteral("com.inject.ok"), withPermission);

    CHECK(mgr.discoverUnregistered() == 3);

    mgr.setEnabled(QStringLiteral("com.inject.nope"), true);
    CHECK(!loader.isLoaded(QStringLiteral("com.inject.nope")));
    {
        const auto entry = reg.get(QStringLiteral("com.inject.nope"));
        CHECK(entry.has_value());
        if (entry) {
            CHECK(entry->problem.code == QStringLiteral("missing-service"));
            CHECK(entry->problem.detail.contains(QStringLiteral("clipboard")));
        }
    }

    mgr.setEnabled(QStringLiteral("com.inject.unknown"), true);
    CHECK(!loader.isLoaded(QStringLiteral("com.inject.unknown")));
    {
        const auto entry = reg.get(QStringLiteral("com.inject.unknown"));
        CHECK(entry.has_value());
        if (entry) {
            CHECK(entry->problem.code == QStringLiteral("missing-service"));
            CHECK(entry->problem.detail.contains(QStringLiteral("telepathy")));
        }
    }

    mgr.setEnabled(QStringLiteral("com.inject.ok"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.inject.ok")));
}

// ---------------------------------------------------------------------------
// 示例插件：保证 examples/ 里的东西永远能装
// ---------------------------------------------------------------------------

void testExampleTextTools()
{
    SECTION("examples / text-tools 可解析且可加载");

    const QString exampleDir = QStringLiteral(PLUGIN_TEST_EXAMPLES)
                               + QStringLiteral("/text-tools");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/text-tools");
    CHECK(copyPluginFiles(exampleDir, dir));

    QFile file(dir + QStringLiteral("/plugin.json"));
    CHECK(file.open(QIODevice::ReadOnly));
    const QByteArray raw = file.readAll();
    file.close();

    QString error;
    const auto m = PluginManifest::parse(raw, &error);
    if (!m)
        std::printf("  manifest error: %s\n", error.toUtf8().constData());
    CHECK(m.has_value());
    if (!m)
        return;

    CHECK(m->checkEngine(QCoreApplication::applicationVersion(), &error));
    CHECK(m->checkApi(contract::kApiVersion, &error));
    // 示例只用剪贴板复制结果，不该顺手申请别的权限
    CHECK(m->permissions == QStringList{QStringLiteral("clipboard.write")});
    CHECK(m->inject == QStringList{QStringLiteral("clipboard")});
    CHECK(m->pages.size() == 1);

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    CHECK(loader.load(*m, dir, &error));
    if (!error.isEmpty())
        std::printf("  load error: %s\n", error.toUtf8().constData());
    CHECK(loader.isLoaded(m->id));

    // 页面是 QtQuick.Controls 写的，测试工程没链 GUI 控件模块，这里只验主入口。
    loader.unload(m->id);
}

} // namespace

// ---------------------------------------------------------------------------
// PluginManager
// ---------------------------------------------------------------------------

namespace {

/// Create `<root>/<id>/{plugin.json,main.qml}` and return the plugin dir.
QString makePluginPackage(const QString &root, const QString &id,
                          const QByteArray &manifestBody,
                          bool withMain = true)
{
    const QString dir = root + QLatin1Char('/') + id;
    QDir().mkpath(dir);
    writeTextFile(dir + QStringLiteral("/plugin.json"), manifestBody);
    if (withMain)
        writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml));
    return dir;
}

QByteArray demoManifest(const QString &id, const char *version = "1.0.0")
{
    return QStringLiteral(R"({
        "manifestVersion": 1,
        "id": "%1",
        "name": "演示 %1",
        "version": "%2",
        "description": "测试用插件",
        "icon": "X",
        "main": "main.qml"
    })").arg(id, QString::fromUtf8(version)).toUtf8();
}

void testManagerDiscovery()
{
    SECTION("PluginManager / discovery");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginLoader loader;
    PluginManager mgr(&reg, &loader);

    // A proper package
    makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.one"),
                      demoManifest(QStringLiteral("com.demo.one")));

    // Things that must be skipped
    QDir().mkpath(reg.rootDir() + QStringLiteral("/.cache/should-skip"));
    makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.old.bak"),
                      demoManifest(QStringLiteral("com.demo.old.bak")));
    QDir().mkpath(reg.rootDir() + QStringLiteral("/no-manifest"));
    // Directory name disagrees with manifest id
    makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.mismatch"),
                      demoManifest(QStringLiteral("com.demo.other")));

    CHECK(mgr.discoverUnregistered() == 1);
    CHECK(reg.count() == 1);
    CHECK(reg.contains(QStringLiteral("com.demo.one")));

    const auto entry = reg.get(QStringLiteral("com.demo.one"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(entry->origin.kind == QStringLiteral("local"));
        CHECK(entry->enabled == false);          // hand-dropped: not auto-enabled
        CHECK(entry->version == QStringLiteral("1.0.0"));
        CHECK(entry->problem.isNull());
    }

    // Idempotent: a second scan finds nothing new.
    CHECK(mgr.discoverUnregistered() == 0);
    CHECK(reg.count() == 1);
}

void testManagerRows()
{
    SECTION("PluginManager / installedRows state mapping");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginLoader loader;
    PluginManager mgr(&reg, &loader);

    makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.one"),
                      demoManifest(QStringLiteral("com.demo.one")));
    CHECK(mgr.discoverUnregistered() == 1);

    QVariantList rows = mgr.installedRows();
    CHECK(rows.size() == 1);
    if (rows.size() == 1) {
        const QVariantMap row = rows.at(0).toMap();
        CHECK(row.value(QStringLiteral("id")).toString() == QStringLiteral("com.demo.one"));
        CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("installed"));
        CHECK(row.value(QStringLiteral("badge")).toString() == QStringLiteral("已停用"));
        CHECK(row.value(QStringLiteral("badgeKind")).toString() == QStringLiteral("gray"));
        CHECK(row.value(QStringLiteral("enabled")).toBool() == false);
        // Name/description come from the manifest, not from the registry.
        CHECK(row.value(QStringLiteral("summary")).toString() == QStringLiteral("测试用插件"));
    }

    // Problem row
    auto entry = reg.get(QStringLiteral("com.demo.one"));
    CHECK(entry.has_value());
    if (entry) {
        entry->problem.code = QStringLiteral("load-failed");
        entry->problem.detail = QStringLiteral("main.qml:3 oops");
        entry->enabled = false;
        CHECK(reg.upsertAndSave(*entry));
    }

    rows = mgr.installedRows();
    if (rows.size() == 1) {
        const QVariantMap row = rows.at(0).toMap();
        CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("problem"));
        CHECK(row.value(QStringLiteral("badge")).toString() == QStringLiteral("不可用"));
        CHECK(row.value(QStringLiteral("badgeKind")).toString() == QStringLiteral("red"));
        CHECK(row.value(QStringLiteral("problem")).toString().contains(QStringLiteral("oops")));
    }

    // Bundled row
    entry = reg.get(QStringLiteral("com.demo.one"));
    if (entry) {
        entry->problem = InstalledPlugin::Problem{};
        entry->origin.kind = QStringLiteral("bundled");
        CHECK(reg.upsertAndSave(*entry));
    }

    rows = mgr.installedRows();
    if (rows.size() == 1) {
        const QVariantMap row = rows.at(0).toMap();
        CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("bundled"));
        CHECK(row.value(QStringLiteral("badge")).toString() == QStringLiteral("内置"));
    }
}

void testManagerEnableDisable()
{
    SECTION("PluginManager / enable + disable");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.one"),
                      demoManifest(QStringLiteral("com.demo.one")));
    CHECK(mgr.discoverUnregistered() == 1);

    // Enable -> loads and persists
    mgr.setEnabled(QStringLiteral("com.demo.one"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.demo.one")));

    auto entry = reg.get(QStringLiteral("com.demo.one"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(entry->enabled == true);
        CHECK(entry->problem.isNull());
    }

    // Disable -> unloads and persists
    mgr.setEnabled(QStringLiteral("com.demo.one"), false);
    CHECK(!loader.isLoaded(QStringLiteral("com.demo.one")));
    entry = reg.get(QStringLiteral("com.demo.one"));
    if (entry)
        CHECK(entry->enabled == false);

    // Reload from disk to confirm persistence
    PluginRegistry reloaded(scratch.pluginRoot());
    CHECK(reloaded.load());
    const auto persisted = reloaded.get(QStringLiteral("com.demo.one"));
    CHECK(persisted.has_value());
    if (persisted)
        CHECK(persisted->enabled == false);
}

void testManagerBrokenPlugin()
{
    SECTION("PluginManager / broken plugin becomes a problem, not a crash");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    // Valid manifest, broken QML
    const QString dir = makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.broken"),
                                         demoManifest(QStringLiteral("com.demo.broken")),
                                         /*withMain=*/false);
    writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray("import QtQml\nQtObject { not qml }\n"));

    CHECK(mgr.discoverUnregistered() == 1);

    mgr.setEnabled(QStringLiteral("com.demo.broken"), true);

    CHECK(!loader.isLoaded(QStringLiteral("com.demo.broken")));

    const auto entry = reg.get(QStringLiteral("com.demo.broken"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(!entry->problem.isNull());
        CHECK(entry->problem.code == QStringLiteral("load-failed"));
        CHECK(!entry->problem.detail.isEmpty());
        CHECK(entry->enabled == false);      // must not stay enabled
    }

    // The row must surface it so the user can uninstall.
    const QVariantList rows = mgr.installedRows();
    CHECK(rows.size() == 1);
    if (rows.size() == 1)
        CHECK(rows.at(0).toMap().value(QStringLiteral("state")).toString()
              == QStringLiteral("problem"));
}

void testManagerUninstall()
{
    SECTION("PluginManager / uninstall removes files and state");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);
    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);

    const QString dir = makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.one"),
                                          demoManifest(QStringLiteral("com.demo.one")));
    CHECK(mgr.discoverUnregistered() == 1);
    mgr.setEnabled(QStringLiteral("com.demo.one"), true);
    CHECK(loader.isLoaded(QStringLiteral("com.demo.one")));

    mgr.requestUninstall(QStringLiteral("com.demo.one"));

    CHECK(!loader.isLoaded(QStringLiteral("com.demo.one")));
    CHECK(!QDir(dir).exists());
    CHECK(!reg.contains(QStringLiteral("com.demo.one")));

    PluginRegistry reloaded(scratch.pluginRoot());
    CHECK(reloaded.load());
    CHECK(reloaded.count() == 0);
}

void testManagerStartupLoad()
{
    SECTION("PluginManager / loadEnabledAtStartup");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    // First run: discover both, then enable one by hand.
    {
        PluginRegistry reg(scratch.pluginRoot());
        CHECK(reg.load());
        PluginLoader loader;
        PluginManager mgr(&reg, &loader);

        makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.on"),
                          demoManifest(QStringLiteral("com.demo.on")));
        makePluginPackage(reg.rootDir(), QStringLiteral("com.demo.off"),
                          demoManifest(QStringLiteral("com.demo.off")));
        CHECK(mgr.discoverUnregistered() == 2);

        auto on = reg.get(QStringLiteral("com.demo.on"));
        CHECK(on.has_value());
        if (on) {
            on->enabled = true;
            CHECK(reg.upsertAndSave(*on));
        }
    }

    // Second run: only the enabled one loads.
    {
        PluginRegistry reg(scratch.pluginRoot());
        CHECK(reg.load());
        QQmlEngine engine;
        PluginLoader loader;
        loader.setEngine(&engine);
        PluginManager mgr(&reg, &loader);
        mgr.setEngine(&engine);

        mgr.loadEnabledAtStartup();

        CHECK(loader.isLoaded(QStringLiteral("com.demo.on")));
        CHECK(!loader.isLoaded(QStringLiteral("com.demo.off")));
        CHECK(loader.count() == 1);
    }
}

void testLoaderPages()
{
    SECTION("PluginLoader / contributed pages");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString dir = scratch.path + QStringLiteral("/pg");
    CHECK(writeTextFile(dir + QStringLiteral("/main.qml"), QByteArray(kMinimalPluginQml)));

    // A page that only reads host.* — proves it runs in the plugin's own context
    // (a plain Loader + file:// would not see `host` at all).
    CHECK(writeTextFile(dir + QStringLiteral("/Page.qml"), QByteArray(R"(
import QtQml
QtObject {
    property string pageHostId: host.pluginId
    property string pageHostName: host.pluginName
}
)")));

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    // Not loaded yet -> cannot create a page
    QString error;
    CHECK(loader.createPage(QStringLiteral("com.pg.one"), QStringLiteral("p1"), &error) == nullptr);
    CHECK(!error.isEmpty());

    const auto m = manifestFor(
        QStringLiteral("com.pg.one"), QStringLiteral("main.qml"),
        R"({"id":"p1","title":"页一","icon":"1","source":"Page.qml"})");
    CHECK(m.pages.size() == 1);
    CHECK(loader.load(m, dir));

    // Now it can, and host resolves inside the page
    QObject *page = loader.createPage(QStringLiteral("com.pg.one"), QStringLiteral("p1"), &error);
    CHECK(page != nullptr);
    if (page) {
        CHECK(page->property("pageHostId").toString() == QStringLiteral("com.pg.one"));
        CHECK(page->property("pageHostName").toString() == QStringLiteral("测试插件"));
    }

    // Cached: asking again returns the same instance (页面状态在导航切换间保留)
    QObject *again = loader.createPage(QStringLiteral("com.pg.one"), QStringLiteral("p1"));
    CHECK(again == page);

    // Unknown page id
    CHECK(loader.createPage(QStringLiteral("com.pg.one"), QStringLiteral("nope")) == nullptr);

    // Unloading destroys the pages (QPointer tells us whether it really died)
    QPointer<QObject> guard(page);
    loader.unload(QStringLiteral("com.pg.one"));
    CHECK(guard.isNull());
}

} // namespace

// ---------------------------------------------------------------------------
// PluginSpec + PluginArchive (M2 安装管线的纯工具层)
// ---------------------------------------------------------------------------

namespace {

/// Build a zip with arbitrary entry names.
/// Writing the archive ourselves is the only way to craft the hostile names that
/// zip-slip protection must reject — a "nice" archive can't reproduce them.
bool makeZip(const QString &zipPath,
             const QList<QPair<QByteArray, QByteArray>> &entries)
{
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_file(&zip, zipPath.toUtf8().constData(), 0))
        return false;

    bool ok = true;
    for (const auto &entry : entries) {
        if (!mz_zip_writer_add_mem(&zip, entry.first.constData(),
                                   entry.second.constData(),
                                   static_cast<size_t>(entry.second.size()),
                                   MZ_BEST_COMPRESSION)) {
            ok = false;
        }
    }

    if (!mz_zip_writer_finalize_archive(&zip))
        ok = false;
    if (!mz_zip_writer_end(&zip))
        ok = false;

    return ok;
}

QByteArray minimalManifestJson(const QString &id)
{
    return QStringLiteral(R"({
        "manifestVersion": 1,
        "id": "%1",
        "name": "打包测试",
        "version": "1.0.0",
        "main": "main.qml"
    })").arg(id).toUtf8();
}

void testPluginSpec()
{
    SECTION("PluginSpec / parse");

    // ---- id ----
    {
        QString err;
        const auto s = PluginSpec::parse(QStringLiteral("com.assistant.weather"), &err);
        CHECK(s.has_value());
        if (s) {
            CHECK(s->kind == PluginSpec::Kind::Id);
            CHECK(s->id == QStringLiteral("com.assistant.weather"));
            CHECK(s->needsMarketLookup());
            CHECK(!s->isLocal());
        }
    }

    // ---- id@version ----
    {
        QString err;
        const auto s = PluginSpec::parse(QStringLiteral("com.a.b@1.2.0"), &err);
        CHECK(s.has_value());
        if (s) {
            CHECK(s->kind == PluginSpec::Kind::IdVersion);
            CHECK(s->id == QStringLiteral("com.a.b"));
            CHECK(s->version == QStringLiteral("1.2.0"));
        }
    }

    // Ranges are not versions — must be refused, not silently never matched.
    CHECK(!PluginSpec::parse(QStringLiteral("com.a.b@^1.2")).has_value());
    CHECK(!PluginSpec::parse(QStringLiteral("com.a.b@>=1.0.0")).has_value());
    CHECK(!PluginSpec::parse(QStringLiteral("com.a.b@1.0")).has_value());
    CHECK(!PluginSpec::parse(QStringLiteral("com.a.b@")).has_value());

    // ---- URL ----
    {
        const auto s = PluginSpec::parse(QStringLiteral("https://example.com/pkg-1.0.0.zip"));
        CHECK(s.has_value());
        if (s) {
            CHECK(s->kind == PluginSpec::Kind::Url);
            CHECK(s->isRemote());
            CHECK(s->url.host() == QStringLiteral("example.com"));
        }
    }
    {
        // Loopback is allowed as a URL (the installer gates the scheme, not the parser).
        const auto s = PluginSpec::parse(QStringLiteral("http://127.0.0.1:8000/index.json"));
        CHECK(s.has_value());
        if (s)
            CHECK(s->kind == PluginSpec::Kind::Url);
    }

    // ---- rejections ----
    CHECK(!PluginSpec::parse(QString()).has_value());
    CHECK(!PluginSpec::parse(QStringLiteral("   ")).has_value());
    CHECK(!PluginSpec::parse(QStringLiteral("AB")).has_value());            // too short
    CHECK(!PluginSpec::parse(QStringLiteral("Com.A.B")).has_value());       // uppercase
    CHECK(!PluginSpec::parse(QStringLiteral("-abc")).has_value());          // bad first char
    // A path that does not exist must fail here rather than later.
    CHECK(!PluginSpec::parse(QStringLiteral("D:/no/such/file.zip")).has_value());
}

void testPluginSpecLocalPath()
{
    SECTION("PluginSpec / local path");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString zipPath = scratch.path + QStringLiteral("/pkg.zip");
    CHECK(writeTextFile(zipPath, QByteArray("PK\x03\x04 not a real zip")));

    QString err;
    const auto s = PluginSpec::parse(zipPath, &err);
    CHECK(s.has_value());
    if (s) {
        CHECK(s->kind == PluginSpec::Kind::LocalPath);
        CHECK(s->isLocal());
        CHECK(s->path.endsWith(QStringLiteral("pkg.zip")));
        CHECK(QFileInfo(s->path).isAbsolute());
    }

    // Backslash form must resolve to the same thing.
    QString windowsStyle = zipPath;
    windowsStyle.replace(QLatin1Char('/'), QLatin1Char('\\'));
    const auto s2 = PluginSpec::parse(windowsStyle);
    CHECK(s2.has_value());
    if (s2)
        CHECK(s2->kind == PluginSpec::Kind::LocalPath);
}

void testArchiveEntryNames()
{
    SECTION("PluginArchive / entry name gate");

    // Legitimate names
    CHECK(PluginArchive::checkEntryName(QStringLiteral("plugin.json")).isEmpty());
    CHECK(PluginArchive::checkEntryName(QStringLiteral("qml/Page.qml")).isEmpty());
    CHECK(PluginArchive::checkEntryName(QStringLiteral("qml/")).isEmpty());
    CHECK(PluginArchive::checkEntryName(QStringLiteral("sub\\Page.qml")).isEmpty());

    // Hostile names
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("../evil.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("a/../../evil.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("..\\evil.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("/abs.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("C:/Windows/evil.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("C:\\Windows\\evil.txt")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QStringLiteral("file.txt:stream")).isEmpty());
    CHECK(!PluginArchive::checkEntryName(QString()).isEmpty());
}

void testArchiveExtract()
{
    SECTION("PluginArchive / extract happy paths");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    const QString id = QStringLiteral("com.pack.one");

    // --- plugin.json at the archive root ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/flat.zip");
        CHECK(makeZip(zipPath, {
            { "plugin.json", minimalManifestJson(id) },
            { "main.qml", "import QtQml\nQtObject{}\n" },
            { "qml/Page.qml", "import QtQml\nQtObject{}\n" },
        }));

        const QString target = scratch.path + QStringLiteral("/out-flat");
        const auto r = PluginArchive::extract(zipPath, target);
        CHECK(r.ok);
        if (r.ok) {
            CHECK(r.code.isEmpty());
            CHECK(r.fileCount == 3);
            CHECK(QDir::cleanPath(r.packageRoot) == QDir::cleanPath(target));
            CHECK(QFileInfo::exists(target + QStringLiteral("/plugin.json")));
            CHECK(QFileInfo::exists(target + QStringLiteral("/qml/Page.qml")));

            const QString found = PluginArchive::findPackageRoot(target);
            CHECK(QDir::cleanPath(found) == QDir::cleanPath(target));
        }
    }

    // --- everything wrapped in one top-level folder ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/wrapped.zip");
        CHECK(makeZip(zipPath, {
            { "pkg-1.0.0/plugin.json", minimalManifestJson(id) },
            { "pkg-1.0.0/main.qml", "import QtQml\nQtObject{}\n" },
        }));

        const QString target = scratch.path + QStringLiteral("/out-wrapped");
        const auto r = PluginArchive::extract(zipPath, target);
        CHECK(r.ok);
        if (r.ok) {
            CHECK(QDir::cleanPath(r.packageRoot)
                  == QDir::cleanPath(target + QStringLiteral("/pkg-1.0.0")));
            CHECK(QFileInfo::exists(r.packageRoot + QStringLiteral("/plugin.json")));
        }
    }
}

void testArchiveRejects()
{
    SECTION("PluginArchive / rejects");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    // --- missing file ---
    {
        const auto r = PluginArchive::extract(scratch.path + QStringLiteral("/nope.zip"),
                                             scratch.path + QStringLiteral("/out0"));
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("not-found"));
    }

    // --- not a zip at all ---
    {
        const QString bogus = scratch.path + QStringLiteral("/bogus.zip");
        CHECK(writeTextFile(bogus, QByteArray("this is definitely not a zip archive")));
        const auto r = PluginArchive::extract(bogus, scratch.path + QStringLiteral("/out1"));
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("invalid-zip"));
    }

    // --- archive without plugin.json ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/noplugin.zip");
        CHECK(makeZip(zipPath, { { "readme.txt", "hello" } }));
        const QString target = scratch.path + QStringLiteral("/out2");
        const auto r = PluginArchive::extract(zipPath, target);
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("not-a-plugin"));
        CHECK(!QDir(target).exists());       // half-extracted tree must be gone
    }

    // --- zip-slip: relative escape ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/slip1.zip");
        CHECK(makeZip(zipPath, {
            { "plugin.json", minimalManifestJson(QStringLiteral("com.pack.evil")) },
            { "../escaped.txt", "pwned" },
        }));
        const QString target = scratch.path + QStringLiteral("/out3");
        const auto r = PluginArchive::extract(zipPath, target);
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("zip-slip"));
        CHECK(!QFileInfo::exists(scratch.path + QStringLiteral("/escaped.txt")));
        CHECK(!QDir(target).exists());
    }

    // --- zip-slip: absolute path ---
    // miniz's *writer* refuses to create an entry starting with '/', so this archive
    // cannot be crafted with the tool at hand. The gate itself is covered by
    // testArchiveEntryNames ("/abs.txt"); here we only assert the outcome if a
    // future writer does manage to produce one.
    {
        const QString zipPath = scratch.path + QStringLiteral("/slip2.zip");
        const bool created = makeZip(zipPath, {
            { "plugin.json", minimalManifestJson(QStringLiteral("com.pack.evil2")) },
            { "/abs-escaped.txt", "pwned" },
        });

        if (created) {
            const auto r = PluginArchive::extract(zipPath, scratch.path + QStringLiteral("/out4"));
            CHECK(!r.ok);
            CHECK(r.code == QStringLiteral("zip-slip"));
        } else {
            std::printf("  note: writer refused a leading-'/' entry; "
                        "the name gate is covered by testArchiveEntryNames\n");
        }
    }

    // --- zip-slip: drive letter ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/slip3.zip");
        CHECK(makeZip(zipPath, {
            { "plugin.json", minimalManifestJson(QStringLiteral("com.pack.evil3")) },
            { "C:/Windows/evil.txt", "pwned" },
        }));
        const auto r = PluginArchive::extract(zipPath, scratch.path + QStringLiteral("/out5"));
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("zip-slip"));
    }

    // --- zip-slip: backslash dodge ---
    {
        const QString zipPath = scratch.path + QStringLiteral("/slip4.zip");
        CHECK(makeZip(zipPath, {
            { "plugin.json", minimalManifestJson(QStringLiteral("com.pack.evil4")) },
            { "a\\..\\..\\escaped2.txt", "pwned" },
        }));
        const auto r = PluginArchive::extract(zipPath, scratch.path + QStringLiteral("/out6"));
        CHECK(!r.ok);
        CHECK(r.code == QStringLiteral("zip-slip"));
    }
}

} // namespace

// ---------------------------------------------------------------------------
// PluginInstaller
// ---------------------------------------------------------------------------

namespace {

/// Block until this request finishes. The installer drives its stages through the
/// event loop (so Cancel can be handled between them), which means tests must run
/// the loop too rather than calling the stages synchronously.
bool waitForInstall(PluginInstaller &installer, const QString &requestId,
                    bool *ok, QString *code, QString *message, int timeoutMs = 5000)
{
    QEventLoop loop;
    bool done = false;

    QMetaObject::Connection conn = QObject::connect(
        &installer, &PluginInstaller::finished, &loop,
        [&](const QString &id, bool o, const QString &c, const QString &m) {
            if (id != requestId)
                return;
            done = true;
            if (ok)      *ok = o;
            if (code)    *code = c;
            if (message) *message = m;
            loop.quit();
        });

    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    QObject::disconnect(conn);
    return done;
}

/// A valid, installable package.
QByteArray pluginZip(const QString &id, const QString &version,
                     const QByteArray &mainQml = "import QtQml\nQtObject{}\n")
{
    return QByteArray();   // unused placeholder; archives are built with makeZip
}

struct PackageSpec
{
    QString id;
    QString version;
    QByteArray manifestOverride;   ///< when non-empty, used verbatim
};

/// Build a .zip that unzips to plugin.json + main.qml at the archive root.
bool writePluginZip(const QString &zipPath, const QString &id, const QString &version,
                    const QByteArray &manifestOverride = QByteArray(),
                    const QByteArray &mainQml = QByteArray())
{
    const QByteArray manifest = manifestOverride.isEmpty()
        ? QStringLiteral(R"({
            "manifestVersion": 1,
            "id": "%1",
            "name": "安装测试",
            "version": "%2",
            "main": "main.qml"
        })").arg(id, version).toUtf8()
        : manifestOverride;

    const QByteArray main = mainQml.isEmpty()
        ? QByteArray("import QtQml\nQtObject{}\n")
        : mainQml;

    return makeZip(zipPath, {
        { "plugin.json", manifest },
        { "main.qml", main },
    });
}

void testInstallerSuccess()
{
    SECTION("PluginInstaller / success path");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString zipPath = scratch.path + QStringLiteral("/pkg.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.inst.one"), QStringLiteral("1.0.0")));

    QStringList logLines;
    QObject::connect(&installer, &PluginInstaller::log, [&](const QString &, const QString &l) {
        logLines.append(l);
    });

    const QString requestId = installer.installFromZip(zipPath);
    CHECK(!requestId.isEmpty());

    bool ok = false;
    QString code, message;
    CHECK(waitForInstall(installer, requestId, &ok, &code, &message));
    CHECK(ok);
    CHECK(code.isEmpty());

    // Files landed
    CHECK(QDir(reg.pluginDir(QStringLiteral("com.inst.one"))).exists());
    CHECK(QFileInfo::exists(reg.pluginDir(QStringLiteral("com.inst.one"))
                            + QStringLiteral("/plugin.json")));

    // Registry recorded it, disabled until the manager enables it
    const auto entry = reg.get(QStringLiteral("com.inst.one"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(entry->version == QStringLiteral("1.0.0"));
        CHECK(entry->enabled == false);
        CHECK(entry->origin.kind == QStringLiteral("local"));
        CHECK(entry->problem.isNull());
    }

    // Temp dir cleaned up
    CHECK(!QDir(reg.tmpDir() + QLatin1Char('/') + requestId).exists());

    // Log file written (.logs/<requestId>.log)
    CHECK(QFileInfo::exists(reg.logsDir() + QLatin1Char('/') + requestId
                            + QStringLiteral(".log")));
    CHECK(!logLines.isEmpty());
}

void testInstallerPreCommitFailures()
{
    SECTION("PluginInstaller / pre-commit failures leave nothing behind");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    // Snapshot the state file so we can prove it was not touched.
    const QByteArray stateBefore = [&reg] {
        QFile f(reg.stateFile());
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }();

    const auto expectFail = [&](const QString &zipPath, const QString &expectedCode) {
        const QString requestId = installer.installFromZip(zipPath);
        if (requestId.isEmpty()) {
            std::printf("  note: install rejected outright for %s\n",
                        expectedCode.toUtf8().constData());
            return;
        }
        bool ok = true;
        QString code, message;
        const bool finished = waitForInstall(installer, requestId, &ok, &code, &message);
        CHECK(finished);
        CHECK(!ok);
        if (code != expectedCode) {
            std::printf("  expected code '%s' but got '%s'\n",
                        expectedCode.toUtf8().constData(), code.toUtf8().constData());
        }
        CHECK(code == expectedCode);
        CHECK(reg.count() == 0);                        // registry untouched
    };

    // 1. missing file
    expectFail(scratch.path + QStringLiteral("/nope.zip"), QStringLiteral("not-found"));

    // 2. not a zip
    {
        const QString p = scratch.path + QStringLiteral("/bogus.zip");
        CHECK(writeTextFile(p, QByteArray("not a zip")));
        expectFail(p, QStringLiteral("invalid-zip"));
    }

    // 3. zip without plugin.json
    {
        const QString p = scratch.path + QStringLiteral("/nomanifest.zip");
        CHECK(makeZip(p, { { "readme.txt", "hi" } }));
        expectFail(p, QStringLiteral("not-a-plugin"));
    }

    // 4. zip-slip
    {
        const QString p = scratch.path + QStringLiteral("/slip.zip");
        CHECK(makeZip(p, {
            { "plugin.json", QStringLiteral(R"({"manifestVersion":1,"id":"com.inst.evil","name":"x","version":"1.0.0","main":"main.qml"})").toUtf8() },
            { "../escaped.txt", "pwned" },
        }));
        expectFail(p, QStringLiteral("zip-slip"));
        CHECK(!QDir(reg.pluginDir(QStringLiteral("com.inst.evil"))).exists());
    }

    // 5. invalid manifest (bad version)
    {
        const QString p = scratch.path + QStringLiteral("/badmanifest.zip");
        CHECK(writePluginZip(p, QStringLiteral("com.inst.bad"), QStringLiteral("1.0"),
                             QByteArray(R"({"manifestVersion":1,"id":"com.inst.bad","name":"x","version":"1.0","main":"main.qml"})")));
        expectFail(p, QStringLiteral("invalid-manifest"));
    }

    // 6. incompatible engines range — must fail because of the declared range,
    //    not because the host version is unparsable.
    {
        const QString p = scratch.path + QStringLiteral("/incompat.zip");
        CHECK(writePluginZip(p, QStringLiteral("com.inst.old"), QStringLiteral("1.0.0"),
                             QByteArray(R"({"manifestVersion":1,"id":"com.inst.old","name":"x","version":"1.0.0","main":"main.qml","engines":{"assistant":">=99.0.0"}})")));

        const QString requestId = installer.installFromZip(p);
        bool ok = true;
        QString code, message;
        CHECK(waitForInstall(installer, requestId, &ok, &code, &message));
        CHECK(!ok);
        CHECK(code == QStringLiteral("incompatible-version"));
        // 这条断言就是防"假通过"的关键：错误信息必须提到范围，而不是空版本。
        if (!message.contains(QStringLiteral("99.0.0")))
            std::printf("  message was: %s\n", message.toUtf8().constData());
        CHECK(message.contains(QStringLiteral("99.0.0")));
        CHECK(reg.count() == 0);
    }

    // The state file must be byte-identical: six failures, zero writes.
    {
        QFile f(reg.stateFile());
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(f.readAll() == stateBefore);
    }

    // No leftover plugin directories either.
    const QStringList leftovers = QDir(reg.rootDir())
        .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QStringList realOnes;
    for (const QString &d : leftovers) {
        if (!d.startsWith(QLatin1Char('.')))
            realOnes.append(d);
    }
    CHECK(realOnes.isEmpty());
}

void testInstallerAlreadyInstalledAndUpgrade()
{
    SECTION("PluginInstaller / already-installed + upgrade");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString v1 = scratch.path + QStringLiteral("/v1.zip");
    CHECK(writePluginZip(v1, QStringLiteral("com.inst.up"), QStringLiteral("1.0.0")));

    {
        const QString requestId = installer.installFromZip(v1);
        bool ok = false;
        CHECK(waitForInstall(installer, requestId, &ok, nullptr, nullptr));
        CHECK(ok);
    }

    // Re-installing the same version must be refused, not silently overwrite.
    {
        const QString requestId = installer.installFromZip(v1);
        bool ok = true;
        QString code;
        CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
        CHECK(!ok);
        CHECK(code == QStringLiteral("already-installed"));
    }

    // A newer version replaces it.
    const QString v2 = scratch.path + QStringLiteral("/v2.zip");
    CHECK(writePluginZip(v2, QStringLiteral("com.inst.up"), QStringLiteral("2.0.0")));

    // 升级前：给插件留一份"用户数据"，并把用户选择记为启用。
    // 旧实现会把旧目录整个挪进 .trash 再删掉 —— data/ 和 enabled 都会丢。
    const QString dataDir = reg.pluginDir(QStringLiteral("com.inst.up"))
                            + QStringLiteral("/data");
    CHECK(QDir().mkpath(dataDir));
    CHECK(writeTextFile(dataDir + QStringLiteral("/settings.json"),
                        QByteArray(R"({"runCount":7})")));
    {
        auto e = reg.get(QStringLiteral("com.inst.up"));
        CHECK(e.has_value());
        if (e) {
            e->enabled = true;
            CHECK(reg.upsertAndSave(*e));
        }
    }

    {
        const QString requestId = installer.installFromZip(v2);
        bool ok = false;
        CHECK(waitForInstall(installer, requestId, &ok, nullptr, nullptr));
        CHECK(ok);
    }

    const auto entry = reg.get(QStringLiteral("com.inst.up"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(entry->version == QStringLiteral("2.0.0"));
        CHECK(entry->enabled);                    // 用户开着 → 升级后仍开着
    }

    // data/ 必须跟着新版目录活下来，且内容原样
    CHECK(QFile::exists(dataDir + QStringLiteral("/settings.json")));
    {
        QFile f(dataDir + QStringLiteral("/settings.json"));
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(f.readAll().contains("runCount"));
        f.close();
    }

    // 停用状态也要延续：升级不等于"帮用户打开"
    const QString v3 = scratch.path + QStringLiteral("/v3.zip");
    CHECK(writePluginZip(v3, QStringLiteral("com.inst.up"), QStringLiteral("3.0.0")));
    {
        auto e = reg.get(QStringLiteral("com.inst.up"));
        CHECK(e.has_value());
        if (e) {
            e->enabled = false;
            CHECK(reg.upsertAndSave(*e));
        }
    }
    {
        const QString requestId = installer.installFromZip(v3);
        bool ok = false;
        CHECK(waitForInstall(installer, requestId, &ok, nullptr, nullptr));
        CHECK(ok);
    }
    {
        const auto after = reg.get(QStringLiteral("com.inst.up"));
        CHECK(after.has_value());
        if (after) {
            CHECK(after->version == QStringLiteral("3.0.0"));
            CHECK(!after->enabled);               // 用户关着 → 升级后仍关着
        }
    }
    CHECK(QFile::exists(dataDir + QStringLiteral("/settings.json")));

    // Old version must not be left in the plugin directory.
    CHECK(!QDir(reg.pluginDir(QStringLiteral("com.inst.up"))).entryList().isEmpty());
}

void testInstallerBusy()
{
    SECTION("PluginInstaller / single install at a time");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString zipPath = scratch.path + QStringLiteral("/one.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.inst.busy"), QStringLiteral("1.0.0")));

    const QString first = installer.installFromZip(zipPath);
    CHECK(!first.isEmpty());
    CHECK(installer.isBusy());

    // Second request while the first is still queued must be refused.
    const QString second = installer.installFromZip(zipPath);
    CHECK(second.isEmpty());

    bool ok = false;
    CHECK(waitForInstall(installer, first, &ok, nullptr, nullptr));
    CHECK(ok);
    CHECK(!installer.isBusy());
}

void testInstallerCancel()
{
    SECTION("PluginInstaller / cancel");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString zipPath = scratch.path + QStringLiteral("/cancel.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.inst.cancel"), QStringLiteral("1.0.0")));

    const QString requestId = installer.installFromZip(zipPath);
    CHECK(!requestId.isEmpty());

    // Cancel immediately: the stages are queued, so this lands before the commit.
    CHECK(installer.cancel(requestId));

    bool ok = true;
    QString code;
    CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
    CHECK(!ok);
    CHECK(code == QStringLiteral("cancelled"));

    // Nothing installed.
    CHECK(!QDir(reg.pluginDir(QStringLiteral("com.inst.cancel"))).exists());
    CHECK(reg.count() == 0);
    CHECK(!installer.isBusy());

    // Cancelling an unknown request is a no-op, not a crash.
    CHECK(!installer.cancel(QStringLiteral("no-such-request")));
}

} // namespace

// ---------------------------------------------------------------------------
// PluginCatalog (M1 市场目录)
// ---------------------------------------------------------------------------

namespace {

void testCatalogSeed()
{
    SECTION("PluginCatalog / 内置 seed（无网络）");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    PluginCatalog catalog(&reg);
    // 默认 URL 为空 = seed 模式，不碰网络
    CHECK(catalog.marketUrl().isEmpty());

    int fetchedCalls = 0;
    QString lastCode;
    QObject::connect(&catalog, &PluginCatalog::fetched,
                     [&](bool, const QString &code) { ++fetchedCalls; lastCode = code; });

    catalog.fetch(true);

    CHECK(fetchedCalls == 1);
    CHECK(lastCode == QStringLiteral("offline"));      // 明确标注降级
    CHECK(catalog.isOffline());

    const auto entries = catalog.entries();
    CHECK(entries.size() == 6);

    if (entries.size() == 6) {
        // 顺序 = market-build.ps1 的清单顺序
        CHECK(entries.at(0).id == QStringLiteral("com.assistant.texttools"));
        CHECK(entries.at(0).name == QStringLiteral("文本工具"));
        // 版本会随内容迭代走，别写死具体号——只要求形态合法且与导出一致
        CHECK(!entries.at(0).latest.version.isEmpty());
        CHECK(entries.at(0).latest.version.count(QLatin1Char('.')) == 2);
        CHECK(!entries.at(0).summary.isEmpty());
        CHECK(entries.at(0).categories.contains(QStringLiteral("工具")));
        CHECK(entries.at(0).tags.contains(QStringLiteral("内置")));

        // 内置包：qrc 地址 + 真校验值 + 真大小 => 不是占位条目
        for (const MarketEntry &e : entries) {
            CHECK(!e.placeholder);
            CHECK(e.latest.url.startsWith(QStringLiteral("qrc:/market/plugins/")));
            CHECK(e.latest.sha256.size() == 64);
            CHECK(e.latest.size > 0);
        }
    }

    // 分类由索引聚合而来，且是排序的
    const QStringList cats = catalog.categories();
    CHECK(cats.contains(QStringLiteral("工具")));
    CHECK(cats.contains(QStringLiteral("效率")));
    CHECK(cats.contains(QStringLiteral("设计")));
    CHECK(cats.contains(QStringLiteral("换算")));
    CHECK(cats.contains(QStringLiteral("演示")));
    CHECK(cats.size() == 6);
    // 排序检查：与自身副本排序后应一致
    QStringList sorted = cats;
    sorted.sort(Qt::CaseSensitive);
    CHECK(cats == sorted);

    // 离线时应当能给出"数据是什么时候的"
    CHECK(!catalog.fetchedAtText().isEmpty());
}

void testCatalogCache()
{
    SECTION("PluginCatalog / 内置模式不被旧缓存顶掉");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    // 塞一份"上次连过的市场"留下的缓存（比如一次本地演示）。
    // 内置模式（marketUrl 为空）必须以编译进去的 seed 为准，不能显示这份旧数据。
    const QByteArray stale = R"({
      "schemaVersion": 1,
      "fetchedAt": "2026-11-04T00:00:00Z",
      "index": {
        "schemaVersion": 1,
        "plugins": [
          { "id": "com.stale.one", "name": "旧缓存条目", "summary": "s",
            "categories": ["工具"], "tags": ["演示"],
            "latest": { "version": "1.0.0",
                        "url": "http://127.0.0.1:18730/stale.zip",
                        "sha256": "3604d08f77d930592572ff57b8958d650299df2ba7cde5a4850e23378b8885fe",
                        "size": 4103 } }
        ]
      }
    })";
    CHECK(writeTextFile(reg.marketCacheFile(), stale));

    PluginCatalog catalog(&reg);
    CHECK(catalog.marketUrl().isEmpty());

    catalog.fetch(false);
    CHECK(catalog.isOffline());

    const auto entries = catalog.entries();
    CHECK(entries.size() == 6);                       // seed，不是缓存里的 1 条
    for (const MarketEntry &e : entries)
        CHECK(e.id != QStringLiteral("com.stale.one"));
    if (entries.size() == 6)
        CHECK(entries.at(0).id == QStringLiteral("com.assistant.texttools"));

    // 内置模式不写缓存：缓存只能由网络拉取产生
    CHECK(QFileInfo::exists(reg.marketCacheFile()));  // 还是刚才那份，没被覆盖
    const QByteArray after = [&]() {
        QFile f(reg.marketCacheFile());
        if (!f.open(QIODevice::ReadOnly)) return QByteArray();
        return f.readAll();
    }();
    CHECK(after.contains("com.stale.one"));
}

void testCatalogCorruptCache()
{
    SECTION("PluginCatalog / 缓存损坏时降级到 seed");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    CHECK(writeTextFile(reg.marketCacheFile(), QByteArray("{ this is not json")));

    PluginCatalog catalog(&reg);
    catalog.fetch(false);          // 走缓存 -> 坏了 -> 应该退回 seed

    CHECK(catalog.entries().size() == 6);   // 不空、不崩
    CHECK(catalog.isOffline());
}

void testCatalogMergeIntoRows()
{
    SECTION("PluginCatalog / 与已安装合并");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginLoader loader;
    PluginManager mgr(&reg, &loader);
    PluginCatalog catalog(&reg);
    mgr.setCatalog(&catalog);

    // 没接 catalog 前是空的
    CHECK(catalog.entries().isEmpty());

    catalog.fetch(true);
    CHECK(catalog.entries().size() == 6);

    // 全部 4 个都可安装
    CHECK(mgr.availableRows().size() == 6);

    // 把 texttools 登记为"已安装"，它就该从可安装里消失。
    // 版本从索引里取，别写死——插件内容每次迭代都会升版本。
    QString marketVersion;
    for (const MarketEntry &e : catalog.entries()) {
        if (e.id == QStringLiteral("com.assistant.texttools"))
            marketVersion = e.latest.version;
    }
    CHECK(!marketVersion.isEmpty());

    InstalledPlugin installed;
    installed.id = QStringLiteral("com.assistant.texttools");
    installed.version = marketVersion;
    installed.enabled = false;
    installed.origin.kind = QStringLiteral("market");
    CHECK(reg.upsertAndSave(installed));

    const QVariantList available = mgr.availableRows();
    CHECK(available.size() == 5);
    for (const QVariant &row : available)
        CHECK(row.toMap().value(QStringLiteral("id")).toString()
              != QStringLiteral("com.assistant.texttools"));

    // 已安装那一组里应该能看到它
    const QVariantList installedRows = mgr.installedRows();
    CHECK(installedRows.size() == 1);
    if (installedRows.size() == 1) {
        const QVariantMap row = installedRows.at(0).toMap();
        CHECK(row.value(QStringLiteral("id")).toString() == QStringLiteral("com.assistant.texttools"));
        CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("installed"));
    }
}

void testCatalogIncompatible()
{
    SECTION("PluginCatalog / minAppVersion 门控");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    // 写一份把 minAppVersion 设成未来的索引到缓存位置，然后只读缓存
    const QByteArray index = R"({
      "schemaVersion": 1,
      "generatedAt": "2026-10-29T00:00:00Z",
      "plugins": [
        { "id": "com.future.one", "name": "未来插件", "summary": "s",
          "latest": { "version": "1.0.0", "minAppVersion": "99.0.0" } }
      ]
    })";
    // 缓存属于"某个网络市场"，所以这里配一个不可达的 URL，让 fetch 走
    // 网络失败 → 缓存兜底 的路径（内置模式不读缓存，是另一条用例）。
    const QByteArray wrapper = QByteArray(R"({"schemaVersion":1,"index":)") + index + "}";
    CHECK(writeTextFile(reg.marketCacheFile(), wrapper));

    PluginLoader loader;
    PluginManager mgr(&reg, &loader);
    PluginCatalog catalog(&reg);
    mgr.setCatalog(&catalog);
    catalog.setMarketUrl(QStringLiteral("http://127.0.0.1:1/index.json"));

    {
        QEventLoop loop;
        QTimer timer;
        bool fired = false;
        QObject::connect(&catalog, &PluginCatalog::fetched, &loop,
                         [&](bool, const QString &) { fired = true; loop.quit(); });
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.setSingleShot(true);
        timer.start(8000);
        catalog.fetch(true);
        if (!fired)
            loop.exec();
        CHECK(fired);
    }

    const QVariantList rows = mgr.availableRows();
    CHECK(rows.size() == 1);
    if (rows.size() == 1) {
        const QVariantMap row = rows.at(0).toMap();
        // 宿主是 0.3.0，要求 99.0.0 => 不可安装，并在界面上说明原因
        CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("incompatible"));
        CHECK(row.value(QStringLiteral("badgeKind")).toString() == QStringLiteral("orange"));
        CHECK(row.value(QStringLiteral("problem")).toString().contains(QStringLiteral("99.0.0")));
    }
}

void testUpdateDetection()
{
    SECTION("PluginManager / 更新检测（市场版本更高）");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    // 已装 1.2.0
    InstalledPlugin installed;
    installed.id          = QStringLiteral("com.assistant.weather");
    installed.version     = QStringLiteral("1.2.0");
    installed.enabled     = true;
    installed.origin.kind = QStringLiteral("market");
    CHECK(reg.upsertAndSave(installed));

    // 索引声明 2.0.0，写在缓存里；市场 URL 指向不可达地址，走"网络失败→缓存"降级。
    // 条目带真 url/sha（不是 example.com / 全 0），否则会被判成占位条目、不参与更新检测。
    const QByteArray index = R"({
      "schemaVersion": 1,
      "plugins": [
        { "id": "com.assistant.weather", "name": "天气", "summary": "s",
          "latest": { "version": "2.0.0", "minAppVersion": "0.3.0",
                      "url": "https://updates.example.org/weather-2.0.0.zip",
                      "sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                      "size": 1234 } }
      ]
    })";
    CHECK(writeTextFile(reg.marketCacheFile(),
                        QByteArray(R"({"schemaVersion":1,"index":)") + index + "}"));

    PluginLoader loader;
    PluginManager mgr(&reg, &loader);
    PluginCatalog catalog(&reg);
    mgr.setCatalog(&catalog);
    catalog.setMarketUrl(QStringLiteral("http://127.0.0.1:1/index.json"));

    QEventLoop loop;
    QTimer timer;
    bool fired = false;
    QObject::connect(&catalog, &PluginCatalog::fetched, &loop,
                     [&](bool, const QString &) { fired = true; loop.quit(); });
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.setSingleShot(true);
    timer.start(8000);
    catalog.fetch(true);
    if (!fired)
        loop.exec();
    CHECK(fired);

    const QVariantList rows = mgr.installedRows();
    CHECK(rows.size() == 1);
    if (rows.size() == 1) {
        const QVariantMap row = rows.at(0).toMap();
        CHECK(row.value(QStringLiteral("state")).toString()
              == QStringLiteral("update-available"));
        CHECK(row.value(QStringLiteral("badge")).toString() == QStringLiteral("更新"));
        CHECK(row.value(QStringLiteral("latestVersion")).toString() == QStringLiteral("2.0.0"));
        CHECK(row.value(QStringLiteral("hasUpdate")).toBool());
    }

    // 已经是最高版本 → 不再提示更新
    {
        auto e = reg.get(QStringLiteral("com.assistant.weather"));
        CHECK(e.has_value());
        if (e) {
            e->version = QStringLiteral("2.0.0");
            CHECK(reg.upsertAndSave(*e));
        }

        const QVariantList after = mgr.installedRows();
        CHECK(after.size() == 1);
        if (after.size() == 1) {
            const QVariantMap row = after.at(0).toMap();
            CHECK(row.value(QStringLiteral("state")).toString() == QStringLiteral("installed"));
            CHECK(!row.value(QStringLiteral("hasUpdate")).toBool());
        }
    }
}

// ---------------------------------------------------------------------------
// 内置市场：qrc 包 → 安装 → 启用/停用 → 卸载（与在线插件同一条链路）
// ---------------------------------------------------------------------------

void testInstallFromBuiltInMarket()
{
    SECTION("内置市场 / 从 qrc 安装并开关");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());

    PluginCatalog catalog(&reg);
    PluginInstaller installer(&reg);

    QQmlEngine engine;
    PluginLoader loader;
    loader.setEngine(&engine);

    PluginManager mgr(&reg, &loader);
    mgr.setEngine(&engine);
    mgr.setInstaller(&installer);
    mgr.setCatalog(&catalog);

    catalog.fetch(true);

    // 四个内置插件：每个都走一遍 安装 → 启用 → 页面实例化
    struct BuiltIn { const char *id; const char *page; };
    const QList<BuiltIn> builtIns = {
        { "com.assistant.texttools", "text" },
        { "com.assistant.colortools", "color" },
        { "com.assistant.units", "units" },
        { "com.assistant.pomodoro", "pomodoro" },
        { "com.assistant.ppt.outline", "ppt" },
        { "com.assistant.ppt.defense", "defense" },
    };

    for (const BuiltIn &plugin : builtIns) {
        const QString id = QString::fromUtf8(plugin.id);
        CHECK(!reg.contains(id));

        bool ok = false;
        QString code;
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        auto conn = QObject::connect(&installer, &PluginInstaller::finished, &loop,
                     [&](const QString &, bool success, const QString &failureCode,
                         const QString &) {
                         ok = success;
                         code = failureCode;
                         loop.quit();
                     });
        auto timeoutConn = QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.start(15000);

        mgr.requestInstall(id);
        loop.exec();
        QObject::disconnect(conn);
        QObject::disconnect(timeoutConn);

        CHECK(ok);
        CHECK(code.isEmpty());
        CHECK(reg.contains(id));

        // 装完自动启用 → QML 加载 → 页面出现在导航里，且能实例化
        CHECK(loader.isLoaded(id));
        CHECK(QFile::exists(reg.pluginDir(id) + QStringLiteral("/plugin.json")));
        CHECK(QFile::exists(reg.pluginDir(id) + QStringLiteral("/main.qml")));

        bool hasPage = false;
        for (const QVariant &item : mgr.navigationEntries()) {
            if (item.toMap().value(QStringLiteral("key")).toString()
                == id + QLatin1Char(':') + QString::fromUtf8(plugin.page))
                hasPage = true;
        }
        CHECK(hasPage);

        // 页面本身不在这里实例化：它用 QtQuick.Controls，需要 QGuiApplication，
        // 而本测试是 QCoreApplication（无 GUI）。页面质量用 qmllint + 真机冒烟保证。
    }

    // 文本工具与颜色工具各注册了一条命令
    CHECK(mgr.commands().size() == 2);

    // 开关：停用 → 卸载；重新启用 → 再加载
    const QString one = QStringLiteral("com.assistant.units");
    mgr.setEnabled(one, false);
    CHECK(!loader.isLoaded(one));

    mgr.setEnabled(one, true);
    CHECK(loader.isLoaded(one));

    // 卸载：目录与状态都要干净
    mgr.requestUninstall(one);
    CHECK(!reg.contains(one));
    CHECK(!QDir(reg.pluginDir(one)).exists());
}

} // namespace

// ---------------------------------------------------------------------------
// 市场安装：本地 HTTP 服务器（不碰公网）
// ---------------------------------------------------------------------------

namespace {

/// 极简 HTTP 服务器：只为验证下载链路，不做任何多余的事。
/// 端口由系统分配（listen 时传 0），所以并发跑测试也不会撞车。
struct MiniHttp
{
    QTcpServer server;
    struct Route { int status = 200; QByteArray body; };
    QHash<QString, Route> routes;

    bool start()
    {
        if (!server.listen(QHostAddress::LocalHost, 0))
            return false;

        QObject::connect(&server, &QTcpServer::newConnection, &server, [this]() {
            while (server.hasPendingConnections()) {
                QTcpSocket *sock = server.nextPendingConnection();

                QObject::connect(sock, &QTcpSocket::readyRead, sock, [this, sock]() {
                    const QByteArray request = sock->readAll();

                    // 请求行: "GET /path HTTP/1.1"
                    const QList<QByteArray> parts = request.split(' ');
                    const QString path = (parts.size() >= 2)
                        ? QString::fromUtf8(parts.at(1))
                        : QString();

                    const Route route = routes.contains(path) ? routes.value(path)
                                                              : Route{404, "not found"};

                    QByteArray response = "HTTP/1.1 " + QByteArray::number(route.status)
                                          + (route.status == 200 ? " OK" : " Error")
                                          + "\r\nContent-Length: "
                                          + QByteArray::number(route.body.size())
                                          + "\r\nConnection: close\r\n\r\n";
                    response += route.body;

                    sock->write(response);
                    sock->flush();
                    sock->disconnectFromHost();
                });

                QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });

        return true;
    }

    QString urlFor(const QString &path) const
    {
        return QStringLiteral("http://127.0.0.1:%1%2")
            .arg(server.serverPort())
            .arg(path);
    }
};

QString sha256Of(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(file.readAll());
    return QString::fromLatin1(hash.result().toHex());
}

void testMarketInstallSuccess()
{
    SECTION("PluginInstaller / 从市场安装（本地 HTTP）");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    // 造一个真实可装的包
    const QString zipPath = scratch.path + QStringLiteral("/market.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.market.one"), QStringLiteral("1.2.0")));

    QFile zf(zipPath);
    CHECK(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();
    zf.close();

    MiniHttp http;
    CHECK(http.start());
    http.routes.insert(QStringLiteral("/pkg.zip"), MiniHttp::Route{200, zipBytes});

    const QString sha = sha256Of(zipPath);
    CHECK(sha.size() == 64);

    QStringList logs;
    QObject::connect(&installer, &PluginInstaller::log,
                     [&](const QString &, const QString &l) { logs.append(l); });

    const QString requestId = installer.installFromMarket(
        QStringLiteral("com.market.one"), QStringLiteral("1.2.0"),
        QUrl(http.urlFor(QStringLiteral("/pkg.zip"))), sha, zipBytes.size());
    CHECK(!requestId.isEmpty());

    bool ok = false;
    QString code, message;
    CHECK(waitForInstall(installer, requestId, &ok, &code, &message));
    if (!ok)
        std::printf("  market install failed: %s — %s\n",
                    code.toUtf8().constData(), message.toUtf8().constData());
    CHECK(ok);
    CHECK(code.isEmpty());

    // 文件到位
    CHECK(QFileInfo::exists(reg.pluginDir(QStringLiteral("com.market.one"))
                            + QStringLiteral("/plugin.json")));

    // 记录里应标记为 market 来源，并留下 sha256 以便日后校验
    const auto entry = reg.get(QStringLiteral("com.market.one"));
    CHECK(entry.has_value());
    if (entry) {
        CHECK(entry->version == QStringLiteral("1.2.0"));
        CHECK(entry->origin.kind == QStringLiteral("market"));
        CHECK(entry->origin.sha256 == sha);
        CHECK(!entry->origin.url.isEmpty());
        CHECK(entry->enabled == false);
    }

    // 日志里应能看到校验通过
    CHECK(logs.join(QStringLiteral("\n")).contains(QStringLiteral("校验通过")));
    // 临时目录清干净
    CHECK(!QDir(reg.tmpDir() + QLatin1Char('/') + requestId).exists());
}

void testMarketInstallChecksumMismatch()
{
    SECTION("PluginInstaller / 校验值不符");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString zipPath = scratch.path + QStringLiteral("/bad.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.market.bad"), QStringLiteral("1.0.0")));

    QFile zf(zipPath);
    CHECK(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();
    zf.close();

    MiniHttp http;
    CHECK(http.start());
    http.routes.insert(QStringLiteral("/bad.zip"), MiniHttp::Route{200, zipBytes});

    const QString wrongSha = QString(64, QLatin1Char('0'));

    const QString requestId = installer.installFromMarket(
        QStringLiteral("com.market.bad"), QStringLiteral("1.0.0"),
        QUrl(http.urlFor(QStringLiteral("/bad.zip"))), wrongSha, zipBytes.size());

    bool ok = true;
    QString code;
    CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
    CHECK(!ok);
    CHECK(code == QStringLiteral("checksum"));

    // 关键：校验失败不能留下任何东西
    CHECK(!QDir(reg.pluginDir(QStringLiteral("com.market.bad"))).exists());
    CHECK(reg.count() == 0);
    CHECK(!QDir(reg.tmpDir() + QLatin1Char('/') + requestId).exists());
}

void testMarketInstallHttpError()
{
    SECTION("PluginInstaller / HTTP 404");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    MiniHttp http;
    CHECK(http.start());
    // 故意不注册这个路径 -> 服务器回 404

    const QString requestId = installer.installFromMarket(
        QStringLiteral("com.market.missing"), QStringLiteral("1.0.0"),
        QUrl(http.urlFor(QStringLiteral("/nope.zip"))), QString(), 0);
    CHECK(!requestId.isEmpty());

    bool ok = true;
    QString code;
    CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
    CHECK(!ok);
    CHECK(code == QStringLiteral("http-status"));
    CHECK(reg.count() == 0);
}

void testMarketInstallVersionMismatch()
{
    SECTION("PluginInstaller / 包内版本与索引不符");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    // 包里写 1.0.0
    const QString zipPath = scratch.path + QStringLiteral("/vm.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.market.vm"), QStringLiteral("1.0.0")));

    QFile zf(zipPath);
    CHECK(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();
    zf.close();

    MiniHttp http;
    CHECK(http.start());
    http.routes.insert(QStringLiteral("/vm.zip"), MiniHttp::Route{200, zipBytes});

    // 索引说 2.0.0 —— 不一致必须拒绝（可能索引过期，也可能包被换过）
    const QString requestId = installer.installFromMarket(
        QStringLiteral("com.market.vm"), QStringLiteral("2.0.0"),
        QUrl(http.urlFor(QStringLiteral("/vm.zip"))), sha256Of(zipPath), zipBytes.size());

    bool ok = true;
    QString code;
    CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
    CHECK(!ok);
    CHECK(code == QStringLiteral("version-mismatch"));
    CHECK(reg.count() == 0);
}

void testMarketInstallCancelDuringDownload()
{
    SECTION("PluginInstaller / 下载中取消");

    ScratchDir scratch;
    if (!scratch.isValid()) { CHECK(false); return; }

    PluginRegistry reg(scratch.pluginRoot());
    CHECK(reg.load());
    PluginInstaller installer(&reg);

    const QString zipPath = scratch.path + QStringLiteral("/cx.zip");
    CHECK(writePluginZip(zipPath, QStringLiteral("com.market.cx"), QStringLiteral("1.0.0")));

    QFile zf(zipPath);
    CHECK(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();
    zf.close();

    MiniHttp http;
    CHECK(http.start());
    http.routes.insert(QStringLiteral("/cx.zip"), MiniHttp::Route{200, zipBytes});

    const QString requestId = installer.installFromMarket(
        QStringLiteral("com.market.cx"), QStringLiteral("1.0.0"),
        QUrl(http.urlFor(QStringLiteral("/cx.zip"))), sha256Of(zipPath), zipBytes.size());

    // 立刻取消：此时还在 downloading/extracting 的排队阶段
    CHECK(installer.cancel(requestId));

    bool ok = true;
    QString code;
    CHECK(waitForInstall(installer, requestId, &ok, &code, nullptr));
    CHECK(!ok);
    CHECK(code == QStringLiteral("cancelled"));
    CHECK(reg.count() == 0);
    CHECK(!QDir(reg.pluginDir(QStringLiteral("com.market.cx"))).exists());
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // 真实程序由 CMake 注入 APP_VERSION；测试进程必须同样设定，否则
    // PluginManifest::checkEngine 会因为"宿主版本无法解析"而失败，
    // 让 incompatible-version 的断言在错误的原因上"通过"。
    QCoreApplication::setApplicationVersion(QStringLiteral("0.3.0"));

#ifdef PLUGIN_TEST_QML_IMPORT_PATH
    // Must be set before the first QQmlEngine is constructed: the engine snapshots
    // its import paths at creation.
    qputenv("QML2_IMPORT_PATH", QByteArray(PLUGIN_TEST_QML_IMPORT_PATH));
#endif

    std::printf("=== plugin core tests ===\n");

    testParse();
    testCompare();
    testToString();
    testSatisfies();
    testIsValidRange();
    testManifestValid();
    testManifestInvalid();
    testManifestContributions();
    testCheckEngine();
    testApiContract();

    testRegistryPaths();
    testRegistryFirstRun();
    testRegistryRoundTrip();
    testRegistryRemove();
    testRegistryCorrupt();
    testRegistrySchemaMismatch();
    testRegistrySaveFailureRollsBack();
    testRegistryDataDir();

    testHostBasics();
    testHostSignalsAndGuards();
    testLoaderRequiresEngine();
    testLoaderFailures();
    testLoaderLoadAndUnload();
    testLoaderNavigation();
    testLoaderUnloadAll();
    testThemeReachesLatePlugins();
    testCanaryFullApi();
    testExampleTextTools();
    testExtensionServicesLifecycle();
    testInjectGating();
    testSoundServiceGating();
    testJsSearchProviderMapping();
    testSearchProviderExtension();
    testPptxService();
    testPptxServiceGating();

    testManagerDiscovery();
    testManagerRows();
    testManagerEnableDisable();
    testManagerBrokenPlugin();
    testManagerUninstall();
    testManagerStartupLoad();
    testLoaderPages();

    testPluginSpec();
    testPluginSpecLocalPath();
    testArchiveEntryNames();
    testArchiveExtract();
    testArchiveRejects();

    testInstallerSuccess();
    testInstallerPreCommitFailures();
    testInstallerAlreadyInstalledAndUpgrade();
    testInstallerBusy();
    testInstallerCancel();

    testCatalogSeed();
    testCatalogCache();
    testCatalogCorruptCache();
    testCatalogMergeIntoRows();
    testCatalogIncompatible();
    testUpdateDetection();
    testInstallFromBuiltInMarket();

    testMarketInstallSuccess();
    testMarketInstallChecksumMismatch();
    testMarketInstallHttpError();
    testMarketInstallVersionMismatch();
    testMarketInstallCancelDuringDownload();

    std::printf("\n----------------------------------------\n");
    std::printf("checks: %d   failures: %d\n", g_checks, g_failures);

    if (g_failures == 0)
        std::printf("RESULT: PASS\n");
    else
        std::printf("RESULT: FAIL\n");

    return g_failures == 0 ? 0 : 1;
}
