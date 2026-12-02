// A7：AppBridge 的 provider + k-way merge 行为
//
// 不碰文件索引（FileProvider 在 setFileIndex 时才挂上），只验证内置项与计算器
// 两条 provider 的合并顺序，以及计算器的输入门禁。

#include <QCoreApplication>

#include <limits>
#include <QtTest>

#include "ui/AppBridge.h"
#include "ui/SearchResult.h"

class TestSearchProviders : public QObject
{
    Q_OBJECT

private:
    static bool resultsContainPlugin(const AppBridge &bridge)
    {
        for (const QVariant &v : bridge.searchResults())
            if (v.toMap().value(QStringLiteral("type")).toString() == QStringLiteral("plugin"))
                return true;
        return false;
    }

private slots:
    void emptyQueryReturnsDefaultList();
    void builtinMatchesByFuzzy();
    void calculatorWinsOnScore();
    void calculatorGatedWithoutOperator();
    void resultsAreSortedByScore();
    void pluginProviderResultsMergeIn();
    void pluginProviderCanBeReplaced();

};

void TestSearchProviders::emptyQueryReturnsDefaultList()
{
    AppBridge bridge;
    bridge.search(QString());
    const auto results = bridge.searchResults();
    QVERIFY(!results.isEmpty());   // 空查询 = 内置命令列表
}

void TestSearchProviders::builtinMatchesByFuzzy()
{
    AppBridge bridge;
    bridge.search(QStringLiteral("notepad"));

    const auto results = bridge.searchResults();
    QVERIFY(!results.isEmpty());
    bool found = false;
    for (const QVariant &v : results) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("title")).toString().contains("Notepad", Qt::CaseInsensitive)) {
            found = true;
            break;
        }
    }
    QVERIFY(found);
}

void TestSearchProviders::calculatorWinsOnScore()
{
    AppBridge bridge;
    bridge.search(QStringLiteral("2+2"));

    const auto results = bridge.searchResults();
    QVERIFY(!results.isEmpty());

    const QVariantMap first = results.first().toMap();
    QCOMPARE(first.value(QStringLiteral("type")).toString(), QStringLiteral("calculator"));
    QCOMPARE(first.value(QStringLiteral("subtitle")).toString(), QStringLiteral("= 4"));
}

void TestSearchProviders::calculatorGatedWithoutOperator()
{
    AppBridge bridge;
    bridge.search(QStringLiteral("2026"));   // 有数字、没有运算符

    const auto results = bridge.searchResults();
    for (const QVariant &v : results) {
        QVERIFY(v.toMap().value(QStringLiteral("type")).toString()
                != QStringLiteral("calculator"));
    }
}

void TestSearchProviders::resultsAreSortedByScore()
{
    AppBridge bridge;
    bridge.search(QStringLiteral("open"));

    const auto results = bridge.searchResults();
    QVERIFY(results.size() >= 2);
    int previous = std::numeric_limits<int>::max();
    for (const QVariant &v : results) {
        const int score = v.toMap().value(QStringLiteral("score")).toInt();
        QVERIFY2(score <= previous, "k-way merge 后必须保持 score 降序");
        previous = score;
    }
}

/// 插件来源：setPluginProviders 之后，插件的行必须真的混进结果，且类型是 plugin。
void TestSearchProviders::pluginProviderResultsMergeIn()
{
    class FakeProvider : public ISearchProvider
    {
    public:
        QString providerId() const override { return QStringLiteral("plugin:fake"); }
        QList<SearchResult> query(const QString &text, int) override
        {
            SearchResult r;
            r.id       = QStringLiteral("plugin:fake:1");
            r.title    = QStringLiteral("插件结果 ") + text;
            r.subtitle = QStringLiteral("来自测试 provider");
            r.type     = SearchResult::Plugin;
            r.score    = 1000;               // 比内置项高，必须排第一
            return {r};
        }
    };

    AppBridge bridge;
    bridge.setPluginProviders({std::make_shared<FakeProvider>()});
    bridge.search(QStringLiteral("颜色"));

    const auto results = bridge.searchResults();
    QVERIFY(!results.isEmpty());
    QCOMPARE(results.first().toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("插件结果 颜色"));
    QCOMPARE(results.first().toMap().value(QStringLiteral("type")).toString(),
             QStringLiteral("plugin"));
}

/// 传空列表 = 插件被卸载/停用：结果里不能再有 plugin 行。
void TestSearchProviders::pluginProviderCanBeReplaced()
{
    class FakeProvider : public ISearchProvider
    {
    public:
        QString providerId() const override { return QStringLiteral("plugin:fake"); }
        QList<SearchResult> query(const QString &, int) override
        {
            SearchResult r;
            r.title = QStringLiteral("插件结果");
            r.type  = SearchResult::Plugin;
            r.score = 1000;
            return {r};
        }
    };

    AppBridge bridge;
    bridge.setPluginProviders({std::make_shared<FakeProvider>()});
    bridge.search(QStringLiteral("任意"));
    QVERIFY(resultsContainPlugin(bridge));

    bridge.setPluginProviders({});
    bridge.search(QStringLiteral("任意"));
    QVERIFY(!resultsContainPlugin(bridge));
}
QTEST_GUILESS_MAIN(TestSearchProviders)
#include "test_search_providers.moc"
