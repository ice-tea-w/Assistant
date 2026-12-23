#include "core/plugin/PluginManager.h"

#include "core/Logger.h"
#include "core/plugin/JsSearchProvider.h"
#include "core/plugin/PluginCatalog.h"
#include "core/plugin/PluginPptxService.h"
#include "core/plugin/PluginInstaller.h"
#include "core/plugin/PluginLoader.h"
#include "core/plugin/PluginRegistry.h"
#include "core/plugin/SemVer.h"

#include "contract/IHostApi.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSValue>
#include <QUrl>
#include <QVariantMap>

#include "core/plugin/PluginHost.h"

namespace {

/// Plugin ids become directory names, so anything we are willing to scan must look
/// like an id. This also filters out `PluginHelper`-style stray folders.
bool looksLikePluginId(const QString &name)
{
    if (name.size() < 3 || name.size() > 64)
        return false;
    if (!(name.at(0).isLetterOrNumber()))
        return false;
    for (const QChar c : name) {
        if (!(c.isLower() || c.isDigit() || c == QLatin1Char('.')
              || c == QLatin1Char('_') || c == QLatin1Char('-')))
            return false;
    }
    return true;
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

// ---------------------------------------------------------------------------
// ctor
// ---------------------------------------------------------------------------

PluginManager::PluginManager(PluginRegistry *registry, PluginLoader *loader, QObject *parent)
    : QObject(parent)
    , m_registry(registry)
    , m_loader(loader)
{
    // ---- 扩展点（插件 API 2）----
    // declared here, before any plugin can load: the set of points is host policy,
    // not something a plugin can invent.
    m_extensions.declare(QLatin1String(contract::extension::kNavPages),
                         QStringLiteral("左侧导航页面"),
                         {QStringLiteral("pageId"), QStringLiteral("title"),
                          QStringLiteral("source")},
                         /*consumed=*/true);
    m_extensions.declare(QLatin1String(contract::extension::kCommands),
                         QStringLiteral("可执行命令"),
                         {QStringLiteral("id"), QStringLiteral("title")},
                         /*consumed=*/true);
    // 搜索源有两个入口：直接 addExtension 传 QVariantMap，或（推荐）
    // host.addSearchProvider(id, title, trigger, priority, query) ——
    // 后者能可靠地把 JS 函数存下来（QJSValue 走 QVariant metatype），
    // 前者在 QVariantMap 转换时可能丢掉函数。
    m_extensions.declare(QLatin1String(contract::extension::kSearchProviders),
                         QStringLiteral("搜索源"),
                         {QStringLiteral("id"), QStringLiteral("title"),
                          QStringLiteral("query")},
                         /*consumed=*/true);

    // ---- 宿主服务（插件 API 2）----
    using namespace contract;

    m_services.registerService(QLatin1String(service::kSettings),
        [](PluginHost *host, const PluginManifest &) {
            return new PluginSettingsService(host);
        });
    m_services.registerService(QLatin1String(service::kNotify),
        [](PluginHost *host, const PluginManifest &) {
            return new PluginNotifyService(host);
        });
    m_services.registerService(QLatin1String(service::kLogger),
        [](PluginHost *host, const PluginManifest &) {
            return new PluginLoggerService(host);
        });
    m_services.registerService(QLatin1String(service::kOpen),
        [](PluginHost *host, const PluginManifest &) {
            return new PluginOpenService(host);
        });
    // 唯一按权限门控的服务：没声明 clipboard.read/write 就没有这个服务可用，
    // 这比"声明了但不拦"更诚实——至少插件拿不到对象。
    m_services.registerService(QLatin1String(service::kClipboard),
        [](PluginHost *host, const PluginManifest &manifest) {
            const bool canRead  = manifest.permissions.contains(
                QLatin1String(capability::kClipboardRead));
            const bool canWrite = manifest.permissions.contains(
                QLatin1String(capability::kClipboardWrite));
            return new PluginClipboardService(canRead, canWrite, host);
        },
        [](const PluginManifest &manifest) {
            return manifest.permissions.contains(QLatin1String(capability::kClipboardRead))
                || manifest.permissions.contains(QLatin1String(capability::kClipboardWrite));
        });

    // 声音：播放提示音/自定义音乐 + 系统文件选择框。同样按权限门控——
    // "能放声音"是能力，不是默认自由。
    m_services.registerService(QLatin1String(service::kSound),
        [](PluginHost *, const PluginManifest &) {
            return new PluginSoundService();
        },
        [](const PluginManifest &manifest) {
            return manifest.permissions.contains(QLatin1String(capability::kSound));
        });

    // PPTX：生成演示文稿并写文件。按 fs.write 门控——"能写文件"是能力，
    // 而且这个服务写到哪里由用户（保存框）或宿主（文档目录）决定，插件拿不到任意路径。
    m_services.registerService(QLatin1String(service::kPptx),
        [](PluginHost *, const PluginManifest &) {
            return new PluginPptxService();
        },
        [](const PluginManifest &manifest) {
            return manifest.permissions.contains(QLatin1String(capability::kFsWrite));
        });

    if (m_loader) {
        // Any load/unload changes what the navigation should show.
        connect(m_loader, &PluginLoader::navigationChanged,
                this, &PluginManager::navigationChanged);
        connect(m_loader, &PluginLoader::loaded, this,
                [this](const QString &) {
                    emit viewChanged();
                    // 插件在 onCompleted 里注册搜索源时，isLoaded 还是 false，
                    // 那一刻收集到的列表是空的；加载完成后必须再推一次。
                    emit searchProvidersChanged();
                });
        connect(m_loader, &PluginLoader::unloaded, this,
                [this](const QString &) {
                    emit viewChanged();
                    emit searchProvidersChanged();
                });

        // Plugin toasts are relayed verbatim; the UI decides the presentation.
        connect(m_loader, &PluginLoader::toastRequested, this,
                [this](const QString &pluginId, const QString &text) {
                    emit toast(QStringLiteral("info"),
                               QStringLiteral("%1：%2").arg(pluginId, text));
                });

        // Hand the registries down; the loader injects them into every PluginHost.
        m_loader->setExtensionRegistry(&m_extensions);
        m_loader->setServiceRegistry(&m_services);
    }

    // A runtime contribution can add or remove a nav entry, so the UI has to re-read.
    connect(&m_extensions, &PluginExtensionRegistry::changed, this,
            [this](const QString &pointId) {
                emit viewChanged();
                if (pointId == QLatin1String(contract::extension::kNavPages))
                    emit navigationChanged();
                if (pointId == QLatin1String(contract::extension::kSearchProviders))
                    emit searchProvidersChanged();
            });
}

void PluginManager::setEngine(QQmlEngine *engine)
{
    if (m_loader)
        m_loader->setEngine(engine);
}

void PluginManager::setInstaller(PluginInstaller *installer)
{
    m_installer = installer;
    if (!m_installer)
        return;

    connect(m_installer, &PluginInstaller::progress, this,
            [this](const QString &requestId, PluginInstaller::Stage stage,
                   int percent, const QString &detail) {
                emit installProgress(requestId, static_cast<int>(stage), percent, detail);
            });

    connect(m_installer, &PluginInstaller::log, this, &PluginManager::installLog);
    connect(m_installer, &PluginInstaller::finished, this, &PluginManager::installFinished);

    // A fresh install is enabled right away: the user just asked for it, and a
    // plugin that lands disabled looks like nothing happened. If loading fails,
    // enablePlugin() records a problem and the row turns red — still honest.
    //
    // An **upgrade** must not flip a plugin the user had switched off: the
    // installer already carried the old `enabled` over, so only re-load when it
    // stays enabled.
    connect(m_installer, &PluginInstaller::installed, this,
            [this](const QString &pluginId, const QString &version,
                   const QString &replacedVersion) {
                const bool isUpgrade = !replacedVersion.isEmpty();

                auto entry = m_registry ? m_registry->get(pluginId) : std::nullopt;
                const bool shouldEnable = entry && entry->enabled;

                if (isUpgrade && !shouldEnable) {
                    Logger::get().info("PluginManager: upgraded {} to v{} (stays disabled)",
                                       pluginId.toStdString(), version.toStdString());
                    emit toast(QStringLiteral("info"),
                               QStringLiteral("已升级到 %1，保持停用状态").arg(version));
                } else {
                    Logger::get().info("PluginManager: installed {} v{}, enabling",
                                       pluginId.toStdString(), version.toStdString());
                    enablePlugin(pluginId);

                    if (entry) {
                        entry->enabled = true;
                        QString error;
                        if (!m_registry->upsertAndSave(*entry, &error))
                            emit toast(QStringLiteral("error"), error);
                    }
                }

                emit viewChanged();
                emit navigationChanged();
            });
}

void PluginManager::setCatalog(PluginCatalog *catalog)
{
    m_catalog = catalog;
    if (!m_catalog)
        return;

    connect(m_catalog, &PluginCatalog::fetched, this,
            [this](bool, const QString &) {
                emit viewChanged();
            });
}

void PluginManager::refreshCatalog(bool force)
{
    if (!m_catalog) {
        emit toast(QStringLiteral("error"), QStringLiteral("市场目录未接入"));
        return;
    }
    m_catalog->fetch(force ? true : false);
}

void PluginManager::installFromZip(const QString &zipPath)
{
    if (!m_installer) {
        emit toast(QStringLiteral("error"), QStringLiteral("安装功能未接入"));
        return;
    }

    if (m_installer->isBusy()) {
        emit toast(QStringLiteral("error"), QStringLiteral("正在安装另一个插件，请稍候"));
        return;
    }

    if (m_installer->installFromZip(zipPath).isEmpty())
        emit toast(QStringLiteral("error"), QStringLiteral("无法开始安装"));
}

void PluginManager::requestInstall(const QString &id)
{
    if (!m_installer) {
        emit toast(QStringLiteral("error"), QStringLiteral("安装功能未接入"));
        return;
    }
    if (!m_catalog) {
        emit toast(QStringLiteral("error"), QStringLiteral("市场目录未接入"));
        return;
    }
    if (m_installer->isBusy()) {
        emit toast(QStringLiteral("error"), QStringLiteral("正在安装另一个插件，请稍候"));
        return;
    }

    const QList<MarketEntry> entries = m_catalog->entries();
    for (const MarketEntry &entry : entries) {
        if (entry.id != id)
            continue;

        if (entry.placeholder) {
            emit toast(QStringLiteral("error"),
                       QStringLiteral("这是示例条目，没有可安装的包"));
            return;
        }

        if (entry.latest.url.isEmpty()) {
            emit toast(QStringLiteral("error"),
                       QStringLiteral("索引里没有这个插件的下载地址"));
            return;
        }

        m_installer->installFromMarket(entry.id, entry.latest.version,
                                       QUrl(entry.latest.url),
                                       entry.latest.sha256,
                                       entry.latest.size);
        return;
    }

    emit toast(QStringLiteral("error"),
               QStringLiteral("市场里找不到这个插件：%1").arg(id));
}

void PluginManager::cancelInstall(const QString &requestId)
{
    if (!m_installer) {
        emit toast(QStringLiteral("error"), QStringLiteral("没有正在进行的安装"));
        return;
    }

    if (!m_installer->cancel(requestId))
        emit toast(QStringLiteral("error"), QStringLiteral("安装已进入最后一步，无法取消"));
}

void PluginManager::setDark(bool dark)
{
    if (m_loader)
        m_loader->setDark(dark);
}

// ---------------------------------------------------------------------------
// manifests
// ---------------------------------------------------------------------------

bool PluginManager::loadManifestFor(const QString &id, PluginManifest *out,
                                    QString *error) const
{
    const auto cached = m_manifests.constFind(id);
    if (cached != m_manifests.constEnd()) {
        if (out)
            *out = *cached;
        return true;
    }

    if (!m_registry) {
        if (error)
            *error = QStringLiteral("注册表不可用");
        return false;
    }

    const QString path = m_registry->pluginDir(id) + QStringLiteral("/plugin.json");
    const QByteArray raw = readAll(path);

    if (raw.isEmpty()) {
        if (error)
            *error = QStringLiteral("找不到 plugin.json：%1").arg(path);
        return false;
    }

    QString parseError;
    const auto manifest = PluginManifest::parse(raw, &parseError);
    if (!manifest) {
        if (error)
            *error = parseError;
        return false;
    }

    if (manifest->id != id) {
        if (error) {
            *error = QStringLiteral("目录名与清单 id 不一致：目录 %1，清单 %2")
                         .arg(id, manifest->id);
        }
        return false;
    }

    m_manifests.insert(id, *manifest);
    if (out)
        *out = *manifest;
    return true;
}

void PluginManager::setProblem(const QString &id, const QString &code,
                               const QString &detail)
{
    if (!m_registry)
        return;

    auto entry = m_registry->get(id);
    if (!entry)
        return;

    entry->problem.code = code;
    entry->problem.detail = detail;
    // A plugin with a problem must not stay enabled, otherwise the next start
    // tries to load it again and fails the same way.
    entry->enabled = false;

    QString error;
    if (!m_registry->upsertAndSave(*entry, &error))
        Logger::get().warn("PluginManager: cannot persist problem for {}", id.toStdString());

    Logger::get().warn("PluginManager: {} -> {} ({})",
                       id.toStdString(), code.toStdString(), detail.toStdString());

    emit viewChanged();
}

// ---------------------------------------------------------------------------
// discovery
// ---------------------------------------------------------------------------

int PluginManager::discoverUnregistered()
{
    if (!m_registry)
        return 0;

    QDir root(m_registry->rootDir());
    if (!root.exists())
        return 0;

    // Only real directories with a plugin.json; dot-prefixed bookkeeping dirs and
    // leftover `.bak` / `.trash` staging are skipped by looksLikePluginId + suffix.
    const QStringList candidates = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    int added = 0;
    for (const QString &name : candidates) {
        if (name.startsWith(QLatin1Char('.')))
            continue;
        if (name.endsWith(QLatin1String(".bak")))
            continue;
        if (!looksLikePluginId(name))
            continue;

        if (m_registry->contains(name))
            continue;

        const QString manifestPath = m_registry->pluginDir(name) + QStringLiteral("/plugin.json");
        if (!QFileInfo::exists(manifestPath))
            continue;

        QString parseError;
        const auto manifest = PluginManifest::parse(readAll(manifestPath), &parseError);
        if (!manifest) {
            Logger::get().warn("PluginManager: skip {} — {}", name.toStdString(),
                               parseError.toStdString());
            continue;
        }

        if (manifest->id != name) {
            Logger::get().warn("PluginManager: skip {} — manifest id is {}",
                               name.toStdString(), manifest->id.toStdString());
            continue;
        }

        InstalledPlugin entry;
        entry.id          = name;
        entry.version     = manifest->version;
        entry.installedAt = QDateTime::currentDateTimeUtc();
        // Hand-dropped plugins are not enabled automatically: the user should see
        // them appear and decide. (Also keeps a broken drop from breaking startup.)
        entry.enabled     = false;
        entry.origin.kind = QStringLiteral("local");
        entry.origin.path = m_registry->pluginDir(name);

        QString saveError;
        if (!m_registry->upsertAndSave(entry, &saveError)) {
            Logger::get().warn("PluginManager: cannot register {} — {}", name.toStdString(),
                               saveError.toStdString());
            continue;
        }

        m_manifests.insert(name, *manifest);
        ++added;
        Logger::get().info("PluginManager: discovered local plugin {}", name.toStdString());
    }

    if (added > 0)
        emit viewChanged();

    return added;
}

// ---------------------------------------------------------------------------
// lifecycle
// ---------------------------------------------------------------------------

bool PluginManager::enablePlugin(const QString &id)
{
    if (!m_registry || !m_loader)
        return false;

    if (m_loader->isLoaded(id))
        return true;

    PluginManifest manifest;
    QString error;
    if (!loadManifestFor(id, &manifest, &error)) {
        setProblem(id, QStringLiteral("invalid-manifest"), error);
        return false;
    }

    if (manifest.isNativeRuntime()) {
        setProblem(id, QStringLiteral("invalid-manifest"),
                   QStringLiteral("本版本不支持原生插件"));
        return false;
    }

    // Environment gate: a plugin that declares a range we do not satisfy is a
    // compatibility problem, not a load failure — the UI should say so.
    if (!manifest.checkEngine(QCoreApplication::applicationVersion(), &error)) {
        setProblem(id, QStringLiteral("incompatible-version"), error);
        return false;
    }

    // API gate: `engines.api` 声明的是"宿主插件 API 面"的区间，与产品版本是两条轴
    // （见 include/contract/IHostApi.h）。旧宿主 + 新插件、新宿主 + 旧插件都靠它挡。
    if (!manifest.checkApi(contract::kApiVersion, &error)) {
        setProblem(id, QStringLiteral("incompatible-version"), error);
        return false;
    }

    // 服务注入门控：`inject` 里有一个不可用，就别让它加载。
    // 半配置的插件会在后面某个调用点才炸，比在这里直接拒绝难查得多。
    const QStringList missing = m_services.unavailableFor(manifest, manifest.inject);
    if (!missing.isEmpty()) {
        setProblem(id, QStringLiteral("missing-service"),
                   QStringLiteral("缺少宿主服务：%1（本机可用：%2）")
                       .arg(missing.join(QStringLiteral(", ")),
                            m_services.names().join(QStringLiteral(", "))));
        return false;
    }

    if (!m_loader->load(manifest, m_registry->pluginDir(id), &error)) {
        setProblem(id, QStringLiteral("load-failed"), error);
        return false;
    }

    // Clear any stale problem now that it actually loads.
    auto entry = m_registry->get(id);
    if (entry && !entry->problem.isNull()) {
        entry->problem = InstalledPlugin::Problem{};
        m_registry->upsertAndSave(*entry);
    }

    return true;
}

void PluginManager::loadEnabledAtStartup()
{
    if (!m_registry || !m_loader)
        return;

    discoverUnregistered();

    const QStringList ids = m_registry->ids();
    for (const QString &id : ids) {
        const auto entry = m_registry->get(id);
        if (!entry)
            continue;

        if (!entry->enabled)
            continue;

        // A previously recorded problem is retried once at startup: the user may
        // have fixed the plugin files by hand.
        enablePlugin(id);
    }

    // Populate the market half. Seed-only mode is synchronous, so the list is
    // complete before the window is shown (no "empty then pops in" flicker).
    refreshCatalog(false);

    emit viewChanged();
    emit navigationChanged();
}

void PluginManager::unloadAll()
{
    if (m_loader)
        m_loader->unloadAll();
}

// ---------------------------------------------------------------------------
// intents
// ---------------------------------------------------------------------------

void PluginManager::setEnabled(const QString &id, bool enabled)
{
    if (!m_registry || !m_loader)
        return;

    auto entry = m_registry->get(id);
    if (!entry) {
        emit toast(QStringLiteral("error"), QStringLiteral("插件未安装：%1").arg(id));
        return;
    }

    if (!enabled) {
        m_loader->unload(id);
        entry->enabled = false;
        // Disabling is an explicit user decision: clear the problem marker so the
        // row reads "已停用" rather than a stale "不可用".
        entry->problem = InstalledPlugin::Problem{};

        QString error;
        if (!m_registry->upsertAndSave(*entry, &error))
            emit toast(QStringLiteral("error"), error);

        emit viewChanged();
        return;
    }

    // Enabling: load first, persist only on success (enablePlugin persists problems).
    if (!enablePlugin(id)) {
        emit toast(QStringLiteral("error"), QStringLiteral("启用失败，详情见插件卡片"));
        return;
    }

    entry = m_registry->get(id);
    if (entry) {
        entry->enabled = true;
        entry->problem = InstalledPlugin::Problem{};
        QString error;
        if (!m_registry->upsertAndSave(*entry, &error))
            emit toast(QStringLiteral("error"), error);
    }

    emit viewChanged();
}

void PluginManager::requestUninstall(const QString &id)
{
    if (!m_registry || !m_loader)
        return;

    const auto entry = m_registry->get(id);
    if (!entry) {
        emit toast(QStringLiteral("error"), QStringLiteral("插件未安装：%1").arg(id));
        return;
    }

    if (entry->origin.kind == QLatin1String("bundled")) {
        emit toast(QStringLiteral("error"), QStringLiteral("内置插件不可卸载"));
        return;
    }

    // Order matters: the QML object must be gone before its files are deleted.
    m_loader->unload(id);
    m_manifests.remove(id);

    const QString dir = m_registry->pluginDir(id);
    bool removed = QDir(dir).removeRecursively();

    if (!removed) {
        // Files may be locked (a plugin dropped a handle, or the user has the folder
        // open). Move the directory aside and let the next start clean it up.
        const QString trash = m_registry->trashDir() + QLatin1Char('/') + id
            + QLatin1Char('-')
            + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));

        QDir().mkpath(m_registry->trashDir());

        if (QDir().rename(dir, trash)) {
            removed = true;
            Logger::get().warn("PluginManager: {} moved to trash ({})", id.toStdString(),
                               trash.toStdString());
        } else {
            Logger::get().error("PluginManager: cannot delete {}", dir.toStdString());
        }
    }

    if (!removed) {
        emit toast(QStringLiteral("error"),
                   QStringLiteral("无法删除插件目录，可能被占用：%1").arg(dir));
        return;
    }

    QString error;
    if (!m_registry->removeAndSave(id, &error)) {
        emit toast(QStringLiteral("error"), error);
        return;
    }

    emit viewChanged();
    emit navigationChanged();
}

void PluginManager::openPluginDir(const QString &id)
{
    if (!m_registry)
        return;

    const QString dir = id.isEmpty() ? m_registry->rootDir() : m_registry->pluginDir(id);

    if (!QFileInfo::exists(dir)) {
        emit toast(QStringLiteral("error"), QStringLiteral("目录不存在：%1").arg(dir));
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

// ---------------------------------------------------------------------------
// rows
// ---------------------------------------------------------------------------

QVariantList PluginManager::rowsFrom(const QStringList &ids) const
{
    QVariantList out;

    for (const QString &id : ids) {
        if (!m_registry)
            break;

        const auto entry = m_registry->get(id);
        if (!entry)
            continue;

        PluginManifest manifest;
        const bool haveManifest = loadManifestFor(id, &manifest, nullptr);

        QVariantMap row;
        row.insert(QStringLiteral("id"), id);
        row.insert(QStringLiteral("name"),
                   haveManifest && !manifest.name.isEmpty() ? manifest.name : id);
        row.insert(QStringLiteral("version"), entry->version);
        row.insert(QStringLiteral("summary"), haveManifest ? manifest.description : QString());
        row.insert(QStringLiteral("icon"), haveManifest ? manifest.icon : QString());
        row.insert(QStringLiteral("enabled"), entry->enabled);
        row.insert(QStringLiteral("percent"), 0);

        QStringList permissions;
        if (haveManifest)
            permissions = manifest.permissions;
        row.insert(QStringLiteral("permissions"), permissions);

        // 更新检测：市场里有比已装版本更高的发行版吗？
        //
        // 内置索引也算：随安装包提供的插件是**真包**（qrc + sha256），有版本升级
        // 就该能提示。只有占位条目（example.com / 全 0 校验值）不参与 —— 点它
        // 是装不上的，提示"更新"只会误导。
        QString latestVersion;
        bool hasUpdate = false;
        if (m_catalog) {
            for (const MarketEntry &candidate : m_catalog->entries()) {
                if (candidate.id != id || candidate.placeholder)
                    continue;
                latestVersion = candidate.latest.version;
                break;
            }

            if (!latestVersion.isEmpty() && latestVersion != entry->version) {
                const auto installed = semver::parse(QStringView(entry->version));
                const auto latest    = semver::parse(QStringView(latestVersion));
                // 版本串解析不了就按"不同即更新"，宁可多提示一次也不漏
                hasUpdate = (installed && latest) ? semver::compare(*latest, *installed) > 0
                                                  : true;
            }
        }

        row.insert(QStringLiteral("latestVersion"), latestVersion);
        row.insert(QStringLiteral("hasUpdate"), hasUpdate);

        // State is decided here, never in QML (LLD §9.3).
        QString state;
        QString badge;
        QString badgeKind;

        if (!entry->problem.isNull()) {
            state = QStringLiteral("problem");
            badge = QStringLiteral("不可用");
            badgeKind = QStringLiteral("red");
        } else if (entry->origin.kind == QLatin1String("bundled")) {
            state = QStringLiteral("bundled");
            badge = QStringLiteral("内置");
            badgeKind = QStringLiteral("gray");
        } else if (hasUpdate) {
            // 更新优先于"已停用"：两件事同时成立时，用户更需要看见能升级
            state = QStringLiteral("update-available");
            badge = QStringLiteral("更新");
            badgeKind = QStringLiteral("accent");
        } else {
            state = QStringLiteral("installed");
            if (!entry->enabled) {
                badge = QStringLiteral("已停用");
                badgeKind = QStringLiteral("gray");
            }
        }

        row.insert(QStringLiteral("state"), state);
        row.insert(QStringLiteral("badge"), badge);
        row.insert(QStringLiteral("badgeKind"), badgeKind);
        row.insert(QStringLiteral("problem"),
                   entry->problem.isNull() ? QString() : entry->problem.detail);

        out.append(row);
    }

    return out;
}

QVariantList PluginManager::installedRows() const
{
    if (!m_registry)
        return {};
    return rowsFrom(m_registry->ids());
}

QVariantList PluginManager::availableRows() const
{
    if (!m_catalog || !m_registry)
        return {};

    QVariantList out;

    const QList<MarketEntry> entries = m_catalog->entries();
    for (const MarketEntry &entry : entries) {
        // Installed plugins live in the first group; showing them twice is noise.
        if (m_registry->contains(entry.id))
            continue;

        QVariantMap row;
        row.insert(QStringLiteral("id"), entry.id);
        row.insert(QStringLiteral("name"), entry.name);
        row.insert(QStringLiteral("version"), entry.latest.version);
        row.insert(QStringLiteral("summary"), entry.summary);
        row.insert(QStringLiteral("icon"), entry.icon);
        row.insert(QStringLiteral("enabled"), false);
        row.insert(QStringLiteral("percent"), 0);
        row.insert(QStringLiteral("permissions"), QStringList());
        row.insert(QStringLiteral("categories"), entry.categories);
        row.insert(QStringLiteral("author"), entry.author);
        row.insert(QStringLiteral("description"), entry.description);
        row.insert(QStringLiteral("changelog"), entry.latest.changelog);
        row.insert(QStringLiteral("downloads"), static_cast<qlonglong>(entry.downloads));

        // 占位条目（example.com / 全 0 校验值）才置灰；随安装包内置的真包
        // 走 qrc: 安装，按钮必须是可点的。
        row.insert(QStringLiteral("demo"), entry.placeholder);

        // State for a not-installed entry. "incompatible" is decided from the
        // index-side minAppVersion so we can grey the button without downloading.
        QString state = QStringLiteral("not-installed");
        QString badge;
        QString badgeKind;
        QString problem;

        const QString minApp = entry.latest.minAppVersion;
        if (!minApp.isEmpty()) {
            const auto app = semver::parse(QStringView(QCoreApplication::applicationVersion()));
            const auto need = semver::parse(QStringView(minApp));
            if (app && need && semver::compare(*app, *need) < 0) {
                state = QStringLiteral("incompatible");
                badge = QStringLiteral("需 ") + minApp;
                badgeKind = QStringLiteral("orange");
                problem = QStringLiteral("需要 Assistant %1，当前 %2")
                              .arg(minApp, QCoreApplication::applicationVersion());
            }
        }

        if (badge.isEmpty() && !entry.tags.isEmpty()) {
            const QString tag = entry.tags.first();
            badge = tag;
            badgeKind = (tag == QStringLiteral("官方")) ? QStringLiteral("accent")
                                                       : QStringLiteral("orange");
        }

        row.insert(QStringLiteral("state"), state);
        row.insert(QStringLiteral("badge"), badge);
        row.insert(QStringLiteral("badgeKind"), badgeKind);
        row.insert(QStringLiteral("problem"), problem);

        out.append(row);
    }

    return out;
}

QVariantList PluginManager::navigationEntries() const
{
    if (!m_loader)
        return {};
    return m_loader->navigationEntries();
}

// ---------------------------------------------------------------------------
// search.providers（`search.providers` 扩展点的消费者，A7 的 ISearchProvider）
// ---------------------------------------------------------------------------

QList<std::shared_ptr<ISearchProvider>> PluginManager::searchProviders() const
{
    QList<std::shared_ptr<ISearchProvider>> out;
    if (!m_loader)
        return out;

    const QVariantList contributed =
        m_extensions.contributions(QLatin1String(contract::extension::kSearchProviders));

    for (const QVariant &item : contributed) {
        const QVariantMap row = item.toMap();
        const QString pluginId = row.value(QStringLiteral("pluginId")).toString();
        if (!m_loader->isLoaded(pluginId))
            continue;

        const QString id = row.value(QStringLiteral("id")).toString();
        const QString title = row.value(QStringLiteral("title")).toString();

        // 契约要求 query 是函数；不是函数的贡献直接跳过（并在加载期就该被拦）。
        const QJSValue fn = row.value(QStringLiteral("query")).value<QJSValue>();
        if (!fn.isCallable()) {
            Logger::get().warn("plugin[{}]: search provider '{}' 没有 query 函数，已跳过",
                               pluginId.toStdString(), id.toStdString());
            continue;
        }

        out.append(std::make_shared<JsSearchProvider>(
            QStringLiteral("plugin:%1:%2").arg(pluginId, id),
            row.value(QStringLiteral("trigger")).toString(),
            row.value(QStringLiteral("priority")).toInt(),
            fn));
    }

    return out;
}

// ---------------------------------------------------------------------------
// commands（`commands` 扩展点的消费者）
// ---------------------------------------------------------------------------

QVariantList PluginManager::commands() const
{
    QVariantList out;

    if (!m_loader)
        return out;

    const QVariantList contributed =
        m_extensions.contributions(QLatin1String(contract::extension::kCommands));

    for (const QVariant &item : contributed) {
        const QVariantMap row = item.toMap();
        const QString pluginId = row.value(QStringLiteral("pluginId")).toString();

        // Only commands whose plugin is actually loaded: a contribution surviving a
        // half-unloaded plugin would be an entry that cannot run.
        if (!m_loader->isLoaded(pluginId))
            continue;

        QVariantMap entry;
        entry.insert(QStringLiteral("pluginId"), pluginId);
        entry.insert(QStringLiteral("id"), row.value(QStringLiteral("id")));
        entry.insert(QStringLiteral("title"), row.value(QStringLiteral("title")));
        entry.insert(QStringLiteral("keyword"), row.value(QStringLiteral("keyword")));
        out.append(entry);
    }

    return out;
}

bool PluginManager::runCommand(const QString &pluginId, const QString &commandId,
                               QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };

    if (!m_loader || !m_loader->isLoaded(pluginId))
        return fail(QStringLiteral("插件未加载：%1").arg(pluginId));

    const QVariantList contributed =
        m_extensions.contributions(QLatin1String(contract::extension::kCommands));

    for (const QVariant &item : contributed) {
        const QVariantMap row = item.toMap();
        if (row.value(QStringLiteral("pluginId")).toString() != pluginId)
            continue;
        if (row.value(QStringLiteral("id")).toString() != commandId)
            continue;

        const QVariant run = row.value(QStringLiteral("run"));
        if (!run.canConvert<QJSValue>())
            return fail(QStringLiteral("命令 %1 没有 run 函数").arg(commandId));

        QJSValue callable = run.value<QJSValue>();
        if (!callable.isCallable())
            return fail(QStringLiteral("命令 %1 的 run 不可调用").arg(commandId));

        const QJSValue result = callable.call();
        if (result.isError())
            return fail(QStringLiteral("命令 %1 抛错：%2").arg(commandId, result.toString()));

        return true;
    }

    return fail(QStringLiteral("没有这个命令：%1").arg(commandId));
}

QObject *PluginManager::acquirePage(const QString &key)
{
    if (!m_loader)
        return nullptr;

    // key format is "<pluginId>:<pageId>"; plugin ids may contain dots but never colons.
    const int sep = key.indexOf(QLatin1Char(':'));
    if (sep <= 0 || sep >= key.size() - 1)
        return nullptr;

    const QString pluginId = key.left(sep);
    const QString pageId   = key.mid(sep + 1);

    QString error;
    QObject *item = m_loader->createPage(pluginId, pageId, &error);

    if (!item && !error.isEmpty()) {
        Logger::get().warn("PluginManager: page {} failed — {}", key.toStdString(),
                           error.toStdString());
        emit toast(QStringLiteral("error"), error);
    }

    return item;
}

bool PluginManager::isOffline() const
{
    return m_catalog ? m_catalog->isOffline() : false;
}

bool PluginManager::isBuiltIn() const
{
    return m_catalog ? m_catalog->isSeedData() : false;
}

QString PluginManager::fetchedAtText() const
{
    return m_catalog ? m_catalog->fetchedAtText() : QString();
}

QStringList PluginManager::categories() const
{
    return m_catalog ? m_catalog->categories() : QStringList();
}
