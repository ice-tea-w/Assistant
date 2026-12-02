#pragma once

#include "core/ISearchProvider.h"

#include <QJSValue>
#include <QString>

/// 把插件注册的 `search.providers` 贡献包成宿主认识的 ISearchProvider。
///
/// 契约（docs/plugins/README.md §4.5）：
///
///   host.addExtension("search.providers", {
///       id: "colors", title: "颜色", trigger: "#", priority: 40,
///       query: function (text, limit) {
///           return [{ title: "#ff8800", subtitle: "RGB 255,136,0", type: "plugin" }]
///       }
///   })
///
/// 生命周期：贡献被 dispose（插件卸载/停用）后，PluginManager 会重建 provider 列表，
/// 这个对象随之销毁；它不持有插件对象，只持有那个 JS 函数值。
class JsSearchProvider : public ISearchProvider
{
public:
    /// @param providerKey 日志用，形如 `plugin:com.x:snippets`
    /// @param trigger 非空时只在查询以它开头时调用（大小写敏感；插件自己可再判断）
    /// @param priority 结果同分时的排序权重（越大越靠前）
    /// @param queryFn 插件的 query(text, limit) 函数；不可调用时 provider 返回空
    JsSearchProvider(QString providerKey, QString trigger, int priority,
                     QJSValue queryFn);

    QString providerId() const override;

    QList<SearchResult> query(const QString &text, int limit) override;

private:
    QString  m_key;
    QString  m_trigger;
    int      m_priority = 0;
    QJSValue m_queryFn;
};
