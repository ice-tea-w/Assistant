#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

/// 生成 PowerPoint 演示文稿（.pptx）。
///
/// 插件只给"内容"（标题、每页要点、主题），版式由宿主统一生成——这样插件不用
/// 也不应该去拼 OOXML。需要清单声明权限 `fs.write`（会写文件）并通过 `inject`
/// 注入 `pptx` 才能拿到本服务。
///
/// 两个出口：
///   * `save(spec, suggestedName)` —— 弹系统保存框，让用户选位置（推荐）；
///   * `saveTo(spec, fileName)`    —— 直接存到「文档/AssistantPPT」，不弹框。
///
/// spec 形状：
///   {
///     theme: "business" | "minimal" | "academic" | "dark",
///     title: "...", subtitle: "...", author: "...", footer: "...",
///     slides: [ { kind: "content"|"section"|"end", title: "...",
///                 subtitle: "...", bullets: ["要点", "  - 子要点"] } ]
///   }
class PluginPptxService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    explicit PluginPptxService(QObject *parent = nullptr);
    /// 测试用：把默认输出目录指定到临时目录（saveTo 会写这里）。
    explicit PluginPptxService(const QString &defaultDir, QObject *parent = nullptr);

    /// 弹出保存框；返回最终路径，取消或失败返回空串（失败原因见 lastError）。
    Q_INVOKABLE QString save(const QVariantMap &spec,
                             const QString &suggestedName = QString());

    /// 直接保存到默认目录（文档/AssistantPPT 或测试指定的目录）。
    Q_INVOKABLE QString saveTo(const QVariantMap &spec,
                               const QString &fileName = QString());

    /// 可选主题：[{id, label}]
    Q_INVOKABLE QVariantList themes() const;

    QString lastError() const;

signals:
    void lastErrorChanged();

private:
    QString writeDeck(const QVariantMap &spec, const QString &path);
    QString defaultDir() const;

    QString m_defaultDir;
    QString m_lastError;
};
