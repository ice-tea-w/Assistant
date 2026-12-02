#pragma once

#include "core/ISearchProvider.h"
#include "core/plugin/PluginManifest.h"
#include "core/plugin/PluginExtensionRegistry.h"
#include "core/plugin/PluginServices.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <memory>

class QQmlEngine;
class PluginRegistry;
class PluginLoader;
class PluginInstaller;
class PluginCatalog;

/// The single business entry point: **the only place that decides ordering**.
///
/// See 插件市场-模块框架.md §2.1 rule A. The four capability modules are deliberately
/// unaware of each other:
///
///   * PluginLoader never installs or writes plugins.json;
///   * PluginRegistry never loads QML;
///   * (later) PluginInstaller never enables anything by itself.
///
/// "Install then enable", "disable then maybe unload", "uninstall must unload first"
/// all live here. That keeps each capability module independently testable and lets
/// the UI express "install without enabling" later.
///
/// M0 scope: local plugins only. PluginCatalog (M1) and PluginInstaller (M2) are
/// optional collaborators — when they are null the market half simply reports empty
/// instead of pretending to work.
class PluginManager : public QObject
{
    Q_OBJECT

public:
    PluginManager(PluginRegistry *registry, PluginLoader *loader,
                  QObject *parent = nullptr);

    /// Inject the engine used by PluginLoader. Must be called before loading.
    void setEngine(QQmlEngine *engine);

    /// Optional (M2). Without it, install intents report "not available".
    void setInstaller(PluginInstaller *installer);

    /// Optional (M1). Without it, the market half reports empty.
    void setCatalog(PluginCatalog *catalog);

    // ---- extension points & services (plugin API 2) ----

    /// Host-wide registries. Owned here; PluginLoader hands them to every PluginHost.
    PluginExtensionRegistry *extensions() { return &m_extensions; }
    PluginServiceRegistry   *services()   { return &m_services; }

    /// Commands contributed by **loaded** plugins, for the UI.
    /// Each entry: { pluginId, id, title, keyword }.
    QVariantList commands() const;

    /// search.providers 的消费者：把插件注册的 query 函数包成 ISearchProvider。
    /// 插件卸载/停用后对应 provider 消失（main.cpp 会整体替换 AppBridge 的列表）。
    QList<std::shared_ptr<ISearchProvider>> searchProviders() const;

    /// Run one contributed command. The command's `run` value must be callable
    /// (a QML/JS function captured at registration time).
    /// @return false when unknown, not callable, or the call threw
    bool runCommand(const QString &pluginId, const QString &commandId,
                    QString *error = nullptr);

    // ---- read side (what the UI consumes) ----

    /// Installed plugins as rows for PluginListModel / QVariantList binding.
    /// Each row: id, name, version, summary, icon, state, badge, badgeKind,
    ///           problem, percent, enabled, permissions
    QVariantList installedRows() const;

    /// Market entries that are not installed yet. Empty until M1 wires PluginCatalog.
    QVariantList availableRows() const;

    /// Pages contributed by loaded plugins (already in navigation-entry form).
    QVariantList navigationEntries() const;

    /// Instantiate (once, then cached) the page identified by "<pluginId>:<pageId>".
    /// Ownership stays in C++; QML only reparents and sizes the returned item.
    QObject *acquirePage(const QString &key);

    bool isOffline() const;

    /// True when the catalog is the built-in index (no market URL configured).
    /// The UI uses it to say 「内置插件」 instead of 「离线缓存」 — same bytes, but
    /// "offline cache" would imply a failed network fetch that never happened.
    bool isBuiltIn() const;
    QString fetchedAtText() const;

    /// Distinct categories across market entries, for the filter chips.
    QStringList categories() const;

    // ---- lifecycle ----

    /// Register hand-dropped plugin directories, then load everything enabled.
    /// Failure for one plugin is recorded as its problem and never blocks the rest.
    void loadEnabledAtStartup();

    /// Unload every plugin (shutdown path).
    void unloadAll();

    /// Scan `<root>/<id>/plugin.json` for directories missing from plugins.json
    /// and register them with origin.kind = "local".
    /// @return how many were newly registered
    int discoverUnregistered();

    // ---- intents from the UI ----

    void setEnabled(const QString &id, bool enabled);
    void requestUninstall(const QString &id);
    void openPluginDir(const QString &id);

    /// Side-load a local .zip. The plugin stays disabled until it loads cleanly.
    void installFromZip(const QString &zipPath);

    /// Install one market entry by id: resolves url/version/sha256 from the catalog
    /// and hands them to PluginInstaller. Reports `not-found` when the id is unknown.
    void requestInstall(const QString &id);

    /// Ask the installer to stop. Reports "太晚了" when the commit already happened.
    void cancelInstall(const QString &requestId);

    /// Re-read the market index (cache -> network -> seed).
    void refreshCatalog(bool force = false);

    /// Emit the current theme to every loaded plugin host.
    void setDark(bool dark);

signals:
    void viewChanged();          ///< any row changed (list must re-read)
    void navigationChanged();    ///< navigation items changed
    /// 插件贡献的检索来源变了（注册/撤销/插件卸载）。main.cpp 据此把
    /// `searchProviders()` 的新列表整体推给 AppBridge。
    void searchProvidersChanged();
    void toast(const QString &level, const QString &text);

    // ---- install progress (forwarded from PluginInstaller) ----
    void installProgress(const QString &requestId, int stage, int percent,
                         const QString &detail);
    void installLog(const QString &requestId, const QString &line);
    void installFinished(const QString &requestId, bool ok, const QString &code,
                         const QString &message);

private:
    /// Read and validate `<pluginDir>/plugin.json`, caching the result.
    bool loadManifestFor(const QString &id, PluginManifest *out, QString *error) const;

    /// Attach or clear a problem record and persist it.
    void setProblem(const QString &id, const QString &code, const QString &detail);

    /// Load one plugin through the loader, recording problems on failure.
    bool enablePlugin(const QString &id);

    QVariantList rowsFrom(const QStringList &ids) const;

    PluginRegistry *m_registry = nullptr;
    PluginLoader   *m_loader   = nullptr;
    PluginInstaller *m_installer = nullptr;
    PluginCatalog   *m_catalog   = nullptr;

    PluginExtensionRegistry m_extensions;
    PluginServiceRegistry   m_services;

    mutable QHash<QString, PluginManifest> m_manifests;
};
