#pragma once

#include <QObject>
#include <QVariantList>
#include <QVector>

#include <memory>
#include <vector>

#include "core/ISearchProvider.h"
#include "ui/SearchResult.h"

class HistoryDatabase;
class FileIndex;

class AppBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY searchResultsChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY visibleChanged)

public:
    explicit AppBridge(QObject *parent = nullptr);

    QVariantList searchResults() const;
    QString statusText() const;
    bool isVisible() const;
    void setVisible(bool visible);

    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE void executeCommand(int index);
    Q_INVOKABLE void activate();
    Q_INVOKABLE void hideWindow();
    Q_INVOKABLE void toggleWindow();
    Q_INVOKABLE void openMainPanel();

    /// 设置页「重建文件索引」：忽略 24h 与空闲闸门，立刻全量扫一次。
    /// 扫完照常发 `indexReady`，界面上的条目数会自己更新。
    Q_INVOKABLE void rebuildFileIndex();

    /// Set the history database (owned by main; AppBridge does not take ownership).
    void setHistoryDatabase(HistoryDatabase *db);

    /// Set the v2 file index (owned by main; AppBridge does not take ownership).
    /// A7 起 v2 是**唯一**实现，不再有 legacy 分支。
    void setFileIndex(FileIndex *index);

    /// Register an indexed application as a searchable/launchable result.
    void addApp(const QString &name, const QString &path);

    /// 插件贡献的检索来源（M4 × A7）。
    ///
    /// 由 main.cpp 在插件加载/卸载、扩展点变化后**整体替换**：AppBridge 不追踪
    /// 插件生命周期，也不持有插件对象——它只拿到已经包好的 provider。
    /// 传空列表等于"现在没有插件来源"。
    void setPluginProviders(const QList<std::shared_ptr<ISearchProvider>> &providers);

signals:
    void searchResultsChanged();
    void statusTextChanged();
    void visibleChanged();
    void commandExecuted(const QString &command);
    void mainPanelRequested();

private:
    void executeAction(const SearchResult &item);
    void setStatus(const QString &text);

    /// k-way merge：各 provider 已按 score 降序，合并后取前 @p limit 条。
    QList<SearchResult> mergeTopK(const QVector<QList<SearchResult>> &lists, int limit) const;

    QList<SearchResult> m_allItems;
    QList<SearchResult> m_searchResults;
    QString m_statusText;
    QString m_lastQuery;   // 最近一次查询：执行结果时用它写搜索历史（A1）
    bool m_visible = false;
    HistoryDatabase *m_historyDb = nullptr;
    FileIndex       *m_fileIndex = nullptr;
    std::vector<std::unique_ptr<ISearchProvider>> m_providers;
    /// 插件来源单独存：可以整体换掉，且和内置来源的生命周期分开。
    QList<std::shared_ptr<ISearchProvider>> m_pluginProviders;
};
