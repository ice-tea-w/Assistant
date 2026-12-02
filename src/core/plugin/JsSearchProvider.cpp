#include "core/plugin/JsSearchProvider.h"

#include "core/Logger.h"

#include <QJSValue>
#include <QJSValueList>
#include <QStringList>
#include <QVariant>

JsSearchProvider::JsSearchProvider(QString providerKey, QString trigger, int priority,
                                   QJSValue queryFn)
    : m_key(std::move(providerKey))
    , m_trigger(std::move(trigger))
    , m_priority(priority)
    , m_queryFn(std::move(queryFn))
{
}

QString JsSearchProvider::providerId() const
{
    return m_key;
}

QList<SearchResult> JsSearchProvider::query(const QString &text, int limit)
{
    QList<SearchResult> out;

    if (!m_queryFn.isCallable())
        return out;

    // trigger 只是"什么时候值得调用"的门槛；前缀本身仍原样传给插件，
    // 由插件决定要不要 strip（有些插件就是想看到 `w 北京` 全文）。
    if (!m_trigger.isEmpty() && !text.startsWith(m_trigger))
        return out;

    QJSValueList args;
    args << QJSValue(text) << QJSValue(limit);

    const QJSValue value = m_queryFn.call(args);
    if (value.isError()) {
        Logger::get().warn("JsSearchProvider[{}]: query() threw — {}",
                           m_key.toStdString(), value.toString().toStdString());
        return out;
    }
    if (!value.isArray())
        return out;

    const int count = value.property(QStringLiteral("length")).toInt();
    for (int i = 0; i < count && out.size() < limit; ++i) {
        const QJSValue item = value.property(static_cast<quint32>(i));
        if (!item.isObject())
            continue;

        const QString title = item.property(QStringLiteral("title")).toString();
        if (title.isEmpty())
            continue;   // 没有标题的结果没法显示，直接丢

        SearchResult result;
        result.title    = title;
        result.subtitle = item.property(QStringLiteral("subtitle")).toString();
        result.path     = item.property(QStringLiteral("path")).toString();
        result.resultText = item.property(QStringLiteral("result")).toString();
        result.id       = item.property(QStringLiteral("id")).toString();
        if (result.id.isEmpty())
            result.id = m_key + QLatin1Char(':') + QString::number(i);

        // score：插件可给 0..1000；没给就按 priority 排（同分时 mergeTopK 用 priority）
        const QJSValue score = item.property(QStringLiteral("score"));
        result.score = score.isNumber() ? score.toInt() : 0;

        const QJSValue prio = item.property(QStringLiteral("priority"));
        result.priority = prio.isNumber() ? prio.toInt() : m_priority;

        // 类型：只有显式声明 url / file 才当作"回车可打开"，其余都是纯展示。
        const QString kind = item.property(QStringLiteral("type")).toString().toLower();
        if (kind == QLatin1String("url"))
            result.type = SearchResult::Url;
        else if (kind == QLatin1String("file"))
            result.type = SearchResult::File;
        else
            result.type = SearchResult::Plugin;

        out.append(result);
    }

    return out;
}
