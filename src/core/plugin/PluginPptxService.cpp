#include "core/plugin/PluginPptxService.h"

#include "core/Logger.h"
#include "core/pptx/PptxBuilder.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>
#include <QStringList>

namespace {

constexpr int kMaxSlides = 80;
constexpr int kMaxBullets = 20;

QString cleanText(const QString &text, int maxLength)
{
    QString t = text.trimmed();
    t.replace(QChar::Null, QLatin1Char(' '));
    if (t.size() > maxLength)
        t.truncate(maxLength);
    return t;
}

/// 把插件传来的 slides 数组转成 PptxSlide；坏数据跳过而不是整份失败。
QList<PptxSlide> slidesFromSpec(const QVariantMap &spec)
{
    QList<PptxSlide> out;
    const QVariantList raw = spec.value(QStringLiteral("slides")).toList();
    for (const QVariant &item : raw) {
        if (out.size() >= kMaxSlides)
            break;
        if (!item.canConvert<QVariantMap>())
            continue;
        const QVariantMap row = item.toMap();

        PptxSlide s;
        s.kind = cleanText(row.value(QStringLiteral("kind")).toString(), 16);
        if (s.kind.isEmpty())
            s.kind = QStringLiteral("content");
        s.title = cleanText(row.value(QStringLiteral("title")).toString(), 120);
        s.subtitle = cleanText(row.value(QStringLiteral("subtitle")).toString(), 300);

        const QVariantList bullets = row.value(QStringLiteral("bullets")).toList();
        for (const QVariant &b : bullets) {
            if (s.bullets.size() >= kMaxBullets)
                break;
            QString text;
            int level = 0;
            if (b.canConvert<QVariantMap>()) {
                const QVariantMap m = b.toMap();
                text = m.value(QStringLiteral("text")).toString();
                level = qBound(0, m.value(QStringLiteral("level"), 0).toInt(), 2);
                text = QString(level * 2, QLatin1Char(' ')) + text;
            } else {
                text = b.toString();
            }
            text = cleanText(text, 300);
            if (!text.isEmpty())
                s.bullets.append(text);
        }
        out.append(s);
    }
    return out;
}

} // namespace

PluginPptxService::PluginPptxService(QObject *parent)
    : QObject(parent)
{
}

PluginPptxService::PluginPptxService(const QString &defaultDir, QObject *parent)
    : QObject(parent)
    , m_defaultDir(defaultDir)
{
}

QString PluginPptxService::lastError() const
{
    return m_lastError;
}

QVariantList PluginPptxService::themes() const
{
    return {
        QVariantMap{{ QStringLiteral("id"), QStringLiteral("business") },
                    { QStringLiteral("label"), QStringLiteral("商务蓝") }},
        QVariantMap{{ QStringLiteral("id"), QStringLiteral("minimal") },
                    { QStringLiteral("label"), QStringLiteral("极简") }},
        QVariantMap{{ QStringLiteral("id"), QStringLiteral("academic") },
                    { QStringLiteral("label"), QStringLiteral("学术绿") }},
        QVariantMap{{ QStringLiteral("id"), QStringLiteral("dark") },
                    { QStringLiteral("label"), QStringLiteral("深色") }},
    };
}

QString PluginPptxService::defaultDir() const
{
    if (!m_defaultDir.isEmpty())
        return m_defaultDir;

    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return docs + QStringLiteral("/AssistantPPT");
}

QString PluginPptxService::writeDeck(const QVariantMap &spec, const QString &path)
{
    m_lastError.clear();

    PptxDeck deck;
    deck.theme = cleanText(spec.value(QStringLiteral("theme")).toString(), 16);
    if (deck.theme.isEmpty())
        deck.theme = QStringLiteral("business");
    deck.title = cleanText(spec.value(QStringLiteral("title")).toString(), 200);
    deck.subtitle = cleanText(spec.value(QStringLiteral("subtitle")).toString(), 300);
    deck.author = cleanText(spec.value(QStringLiteral("author")).toString(), 200);
    deck.footer = cleanText(spec.value(QStringLiteral("footer")).toString(), 200);
    deck.slides = slidesFromSpec(spec);

    // 没有内容页也算一次成功的"生成"：至少给一页致谢，而不是报错
    if (deck.slides.isEmpty()) {
        PptxSlide end;
        end.kind = QStringLiteral("end");
        end.title = QStringLiteral("谢谢");
        end.subtitle = QStringLiteral("欢迎提问");
        deck.slides.append(end);
    }

    QString error;
    if (!buildPptxFile(deck, path, &error)) {
        m_lastError = error;
        emit lastErrorChanged();
        Logger::get().warn("pptx: 生成失败 — {}", error.toStdString());
        return QString();
    }

    Logger::get().info("pptx: 已生成 {}（{} 页）", path.toStdString(), 1 + deck.slides.size());
    emit lastErrorChanged();
    return path;
}

QString PluginPptxService::save(const QVariantMap &spec, const QString &suggestedName)
{
    m_lastError.clear();

    // 测试/无 GUI 环境不弹模态对话框
    if (!qobject_cast<QApplication *>(QCoreApplication::instance())) {
        m_lastError = QStringLiteral("没有可用的图形界面");
        emit lastErrorChanged();
        return QString();
    }

    QString name = cleanText(suggestedName, 80);
    if (name.isEmpty())
        name = QStringLiteral("演示文稿");
    if (!name.endsWith(QStringLiteral(".pptx"), Qt::CaseInsensitive))
        name += QStringLiteral(".pptx");

    const QString dir = defaultDir();
    QDir().mkpath(dir);

    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("保存演示文稿"), dir + QLatin1Char('/') + name,
        QStringLiteral("PowerPoint 演示文稿 (*.pptx)"));
    if (path.isEmpty())
        return QString();          // 用户取消

    QString finalPath = path;
    if (!finalPath.endsWith(QStringLiteral(".pptx"), Qt::CaseInsensitive))
        finalPath += QStringLiteral(".pptx");
    return writeDeck(spec, finalPath);
}

QString PluginPptxService::saveTo(const QVariantMap &spec, const QString &fileName)
{
    m_lastError.clear();

    QString name = cleanText(fileName, 80);
    if (name.isEmpty())
        name = QStringLiteral("演示文稿-%1")
                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    if (!name.endsWith(QStringLiteral(".pptx"), Qt::CaseInsensitive))
        name += QStringLiteral(".pptx");

    const QString path = defaultDir() + QLatin1Char('/') + name;
    return writeDeck(spec, path);
}
