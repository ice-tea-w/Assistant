#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

/// 一页幻灯片（封面由 builder 自动根据 PptxDeck 的 title/subtitle/author 生成）。
struct PptxSlide
{
    QString     kind = QStringLiteral("content");  ///< content | section | end
    QString     title;
    QString     subtitle;
    QStringList bullets;   ///< 允许 "  - 子项" 表示二级要点
};

/// 一份演示文稿的内容规格。builder 不关心它从哪来（QML、测试、脚本）。
struct PptxDeck
{
    QString          theme = QStringLiteral("business");  ///< business | minimal | academic | dark
    QString          title;
    QString          subtitle;
    QString          author;
    QString          footer;   ///< 页脚左侧文字；留空则用 title
    QList<PptxSlide> slides;
};

/// 把 @p deck 生成 .pptx 并写到 @p outPath（原子写）。
/// 失败返回 false，@p error 带一句可读原因。
bool buildPptxFile(const PptxDeck &deck, const QString &outPath, QString *error = nullptr);

/// 同上，但返回内存中的 .pptx 字节（测试用）。
QByteArray buildPptxBytes(const PptxDeck &deck, QString *error = nullptr);
