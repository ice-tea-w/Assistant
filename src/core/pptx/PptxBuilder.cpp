#include "core/pptx/PptxBuilder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <miniz.h>

namespace {

// 16:9 幻灯片尺寸（EMU），和资源里的 assistant-blank.pptx 一致
constexpr int kSlideW = 12191695;
constexpr int kSlideH = 6858000;

struct Theme
{
    QString bg;
    QString coverBg;
    QString title;
    QString body;
    QString muted;
    QString accent;
    QString coverTitle;
    QString coverSub;
};

Theme themeFor(const QString &key)
{
    if (key == QLatin1String("minimal"))
        return { QStringLiteral("FAFAFA"), QStringLiteral("1F1F1F"),
                 QStringLiteral("1F1F1F"), QStringLiteral("444444"),
                 QStringLiteral("8A8A8A"), QStringLiteral("2B2B2B"),
                 QStringLiteral("FFFFFF"), QStringLiteral("CCCCCC") };
    if (key == QLatin1String("academic"))
        return { QStringLiteral("F7FBF8"), QStringLiteral("1F5135"),
                 QStringLiteral("1F5135"), QStringLiteral("2F3B33"),
                 QStringLiteral("6E7F73"), QStringLiteral("3F8F5C"),
                 QStringLiteral("FFFFFF"), QStringLiteral("CFE3D6") };
    if (key == QLatin1String("dark"))
        return { QStringLiteral("14181D"), QStringLiteral("0E1114"),
                 QStringLiteral("F2F5F8"), QStringLiteral("D5DCE4"),
                 QStringLiteral("8C98A6"), QStringLiteral("3A6EA5"),
                 QStringLiteral("FFFFFF"), QStringLiteral("9FB0C2") };
    // business（默认）
    return { QStringLiteral("FFFFFF"), QStringLiteral("1F3A5F"),
             QStringLiteral("1F3A5F"), QStringLiteral("333B45"),
             QStringLiteral("7A8798"), QStringLiteral("2E6DA4"),
             QStringLiteral("FFFFFF"), QStringLiteral("C9D6E5") };
}

QString esc(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

QString runPr(int size, const QString &color, bool bold)
{
    return QStringLiteral(
               "<a:rPr lang=\"zh-CN\" altLang=\"en-US\" sz=\"%1\" b=\"%2\" dirty=\"0\">"
               "<a:solidFill><a:srgbClr val=\"%3\"/></a:solidFill>"
               "<a:latin typeface=\"Microsoft YaHei\"/><a:ea typeface=\"Microsoft YaHei\"/>"
               "<a:cs typeface=\"Arial\"/></a:rPr>")
        .arg(size)
        .arg(bold ? 1 : 0)
        .arg(color);
}

/// 一段纯文本（无项目符号）。align: l / ctr / r
QString textPara(const QString &text, int size, const QString &color, bool bold,
                 const QString &align = QStringLiteral("l"))
{
    return QStringLiteral("<a:p><a:pPr algn=\"%1\"/>").arg(align)
           + QStringLiteral("<a:r>") + runPr(size, color, bold)
           + QStringLiteral("<a:t>") + esc(text) + QStringLiteral("</a:t></a:r></a:p>");
}

/// 一段带项目符号的文本。level 0/1/2。
QString bulletPara(const QString &text, int size, const QString &color, int level)
{
    static const char *const marks[] = { "•", "–", "·" };
    const int lv = qBound(0, level, 2);
    const int marL = 342900 + lv * 342900;

    QString pPr =
        QStringLiteral("<a:pPr marL=\"%1\" indent=\"-342900\">"
                       "<a:lnSpc><a:spcPct val=\"108000\"/></a:lnSpc>"
                       "<a:spcAft><a:spcPts val=\"500\"/></a:spcAft>"
                       "<a:buFont typeface=\"Arial\"/>"
                       "<a:buChar char=\"%2\"/></a:pPr>")
            .arg(marL)
            .arg(QString::fromUtf8(marks[lv]));

    return QStringLiteral("<a:p>") + pPr + QStringLiteral("<a:r>")
           + runPr(size, color, false)
           + QStringLiteral("<a:t>") + esc(text) + QStringLiteral("</a:t></a:r></a:p>");
}

QString textBox(int id, const QString &name, int x, int y, int cx, int cy,
                const QString &anchor, const QString &paragraphs)
{
    return QStringLiteral(
               "<p:sp><p:nvSpPr><p:cNvPr id=\"%1\" name=\"%2\"/>"
               "<p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr>"
               "<p:spPr><a:xfrm><a:off x=\"%3\" y=\"%4\"/><a:ext cx=\"%5\" cy=\"%6\"/></a:xfrm>"
               "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr>"
               "<p:txBody><a:bodyPr wrap=\"square\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" "
               "anchor=\"%7\"/><a:lstStyle/>%8</p:txBody></p:sp>")
        .arg(id)
        .arg(name)
        .arg(x)
        .arg(y)
        .arg(cx)
        .arg(cy)
        .arg(anchor)
        .arg(paragraphs);
}

QString rectangle(int id, int x, int y, int cx, int cy, const QString &color)
{
    return QStringLiteral(
               "<p:sp><p:nvSpPr><p:cNvPr id=\"%1\" name=\"Bar %1\"/>"
               "<p:cNvSpPr/><p:nvPr/></p:nvSpPr>"
               "<p:spPr><a:xfrm><a:off x=\"%2\" y=\"%3\"/><a:ext cx=\"%4\" cy=\"%5\"/></a:xfrm>"
               "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>"
               "<a:solidFill><a:srgbClr val=\"%6\"/></a:solidFill>"
               "<a:ln><a:noFill/></a:ln></p:spPr></p:sp>")
        .arg(id)
        .arg(x)
        .arg(y)
        .arg(cx)
        .arg(cy)
        .arg(color);
}

QString slideXml(const QString &bg, const QString &shapes)
{
    return QStringLiteral(
               "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
               "<p:sld xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
               "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
               "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">"
               "<p:cSld><p:bg><p:bgPr><a:solidFill><a:srgbClr val=\"%1\"/></a:solidFill>"
               "<a:effectLst/></p:bgPr></p:bg><p:spTree>"
               "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>"
               "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/>"
               "<a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>"
               "%2</p:spTree></p:cSld>"
               "<p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>")
        .arg(bg, shapes);
}

/// 解析 "  - 子项" / "- 要点" 形式的行：返回 level 和去掉前缀后的文本。
void parseBullets(const QStringList &raw, QList<QPair<QString, int>> *out)
{
    for (const QString &line : raw) {
        int spaces = 0;
        while (spaces < line.size() && line.at(spaces) == QLatin1Char(' '))
            ++spaces;
        QString text = line.mid(spaces).trimmed();
        if (text.startsWith(QStringLiteral("- ")) || text.startsWith(QStringLiteral("* "))
            || text.startsWith(QStringLiteral("• "))) {
            text = text.mid(2).trimmed();
        }
        if (text.isEmpty())
            continue;
        const int level = spaces >= 4 ? 2 : (spaces >= 2 ? 1 : 0);
        out->append({ text, level });
    }
}

QString footerShapes(int pageNo, int total, const Theme &t, const QString &footerText)
{
    QString shapes;
    if (!footerText.isEmpty()) {
        shapes += textBox(50, QStringLiteral("Footer"), 685800, 6360000, 9000000, 280000,
                          QStringLiteral("t"),
                          textPara(footerText, 1000, t.muted, false));
    }
    shapes += textBox(51, QStringLiteral("PageNo"), 10500095, 6360000, 1000000, 280000,
                      QStringLiteral("t"),
                      textPara(QStringLiteral("%1 / %2").arg(pageNo).arg(total), 1000, t.muted,
                               false, QStringLiteral("r")));
    return shapes;
}

QString coverXml(const PptxDeck &deck, const Theme &t)
{
    QString shapes = rectangle(2, 0, 0, 137160, kSlideH, t.accent);
    shapes += textBox(3, QStringLiteral("CoverTitle"), 914400, 2286000, 10363200, 1400000,
                      QStringLiteral("t"),
                      textPara(deck.title.isEmpty() ? QStringLiteral("未命名演示") : deck.title,
                               4000, t.coverTitle, true));
    shapes += rectangle(4, 914400, 3760000, 1600000, 45720, t.accent);
    if (!deck.subtitle.isEmpty()) {
        shapes += textBox(5, QStringLiteral("CoverSub"), 914400, 3920000, 10363200, 800000,
                          QStringLiteral("t"),
                          textPara(deck.subtitle, 2000, t.coverSub, false));
    }
    if (!deck.author.isEmpty()) {
        shapes += textBox(6, QStringLiteral("CoverAuthor"), 914400, 5750000, 10363200, 400000,
                          QStringLiteral("t"),
                          textPara(deck.author, 1400, t.coverSub, false));
    }
    return slideXml(t.coverBg, shapes);
}

QString sectionXml(const PptxSlide &s, const Theme &t, int partNo, int pageNo, int total,
                   const QString &footerText)
{
    QString shapes = rectangle(2, 0, 0, 137160, kSlideH, t.accent);
    shapes += textBox(3, QStringLiteral("Part"), 914400, 2080000, 8000000, 400000,
                      QStringLiteral("t"),
                      textPara(QStringLiteral("PART %1").arg(partNo, 2, 10, QLatin1Char('0')),
                               1200, t.accent, true));
    shapes += textBox(4, QStringLiteral("SectionTitle"), 914400, 2500000, 10363200, 1100000,
                      QStringLiteral("t"), textPara(s.title, 3400, t.coverTitle, true));
    shapes += rectangle(5, 914400, 3700000, 1371600, 45720, t.accent);
    if (!s.subtitle.isEmpty()) {
        shapes += textBox(6, QStringLiteral("SectionSub"), 914400, 3900000, 10363200, 800000,
                          QStringLiteral("t"), textPara(s.subtitle, 1600, t.coverSub, false));
    }
    shapes += footerShapes(pageNo, total, t, footerText);
    return slideXml(t.coverBg, shapes);
}

QString contentXml(const PptxSlide &s, const Theme &t, int pageNo, int total,
                   const QString &footerText)
{
    QString shapes = rectangle(2, 0, 0, kSlideW, 76200, t.accent);
    shapes += textBox(3, QStringLiteral("Title"), 685800, 457200, 10820095, 700000,
                      QStringLiteral("t"), textPara(s.title, 2800, t.title, true));
    shapes += rectangle(4, 685800, 1200000, 1371600, 45720, t.accent);

    QString body;
    if (!s.subtitle.isEmpty())
        body += textPara(s.subtitle, 1500, t.muted, false);
    QList<QPair<QString, int>> bullets;
    parseBullets(s.bullets, &bullets);
    for (const auto &b : bullets)
        body += bulletPara(b.first, b.second == 0 ? 1800 : 1600, t.body, b.second);

    if (!body.isEmpty()) {
        shapes += textBox(5, QStringLiteral("Body"), 685800, 1500000, 10820095, 4400000,
                          QStringLiteral("t"), body);
    }
    shapes += footerShapes(pageNo, total, t, footerText);
    return slideXml(t.bg, shapes);
}

QString endXml(const PptxSlide &s, const Theme &t)
{
    QString shapes = rectangle(2, 0, 0, 137160, kSlideH, t.accent);
    shapes += textBox(3, QStringLiteral("EndTitle"), 914400, 2580000, 10363200, 1300000,
                      QStringLiteral("ctr"),
                      textPara(s.title.isEmpty() ? QStringLiteral("谢谢") : s.title, 4000,
                               t.coverTitle, true, QStringLiteral("ctr")));
    shapes += textBox(4, QStringLiteral("EndSub"), 914400, 3950000, 10363200, 800000,
                      QStringLiteral("t"),
                      textPara(s.subtitle.isEmpty() ? QStringLiteral("欢迎提问") : s.subtitle,
                               1800, t.coverSub, false, QStringLiteral("ctr")));
    return slideXml(t.coverBg, shapes);
}

bool setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

} // namespace

QByteArray buildPptxBytes(const PptxDeck &deck, QString *error)
{
    QFile tplFile(QStringLiteral(":/templates/assistant-blank.pptx"));
    if (!tplFile.open(QIODevice::ReadOnly))
        return setError(error, QStringLiteral("缺少内置 PPTX 母版")), QByteArray();
    const QByteArray tpl = tplFile.readAll();

    // ---- 读模板（把 zip 全部读进内存，稍后重排）----
    mz_zip_archive reader{};
    if (!mz_zip_reader_init_mem(&reader, tpl.constData(), static_cast<size_t>(tpl.size()), 0)) {
        setError(error, QStringLiteral("内置 PPTX 母版不是有效的 zip"));
        return {};
    }

    struct Part { QString name; QByteArray bytes; };
    QList<Part> parts;
    const mz_uint count = mz_zip_reader_get_num_files(&reader);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&reader, i, &st))
            continue;
        size_t size = 0;
        void *data = mz_zip_reader_extract_to_heap(&reader, i, &size, 0);
        if (!data)
            continue;
        parts.append({ QString::fromUtf8(st.m_filename),
                       QByteArray(static_cast<const char *>(data), static_cast<int>(size)) });
        mz_free(data);
    }
    mz_zip_reader_end(&reader);

    // ---- 幻灯片 ----
    const Theme t = themeFor(deck.theme);
    const int total = 1 + deck.slides.size();
    const QString footerText = deck.footer.isEmpty() ? deck.title : deck.footer;

    QList<QByteArray> slides;
    slides.append(coverXml(deck, t).toUtf8());

    int partNo = 0;
    for (int i = 0; i < deck.slides.size(); ++i) {
        const PptxSlide &s = deck.slides.at(i);
        const int pageNo = i + 2;
        const QString kind = s.kind.isEmpty() ? QStringLiteral("content") : s.kind;

        if (kind == QLatin1String("section")) {
            ++partNo;
            slides.append(sectionXml(s, t, partNo, pageNo, total, footerText).toUtf8());
        } else if (kind == QLatin1String("end")) {
            slides.append(endXml(s, t).toUtf8());
        } else {
            slides.append(contentXml(s, t, pageNo, total, footerText).toUtf8());
        }
    }

    const int slideCount = slides.size();

    // ---- 改写 presentation.xml / rels / [Content_Types].xml ----
    QString presXml;
    QString presRels;
    QString contentTypes;
    bool havePres = false, haveRels = false, haveTypes = false;

    for (const Part &p : parts) {
        if (p.name == QLatin1String("ppt/presentation.xml")) {
            presXml = QString::fromUtf8(p.bytes);
            havePres = true;
        } else if (p.name == QLatin1String("ppt/_rels/presentation.xml.rels")) {
            presRels = QString::fromUtf8(p.bytes);
            haveRels = true;
        } else if (p.name == QLatin1String("[Content_Types].xml")) {
            contentTypes = QString::fromUtf8(p.bytes);
            haveTypes = true;
        }
    }
    if (!havePres || !haveRels || !haveTypes) {
        setError(error, QStringLiteral("内置 PPTX 母版缺少必要的部件"));
        return {};
    }

    // 关系 id：从现有最大值往后排
    int maxRid = 0;
    const QRegularExpression ridRe(QStringLiteral("Id=\"rId(\\d+)\""));
    auto ridIt = ridRe.globalMatch(presRels);
    while (ridIt.hasNext()) {
        maxRid = qMax(maxRid, ridIt.next().captured(1).toInt());
    }

    QString sldIdLst = QStringLiteral("<p:sldIdLst>");
    QString addRels;
    QString addOverrides;
    for (int i = 0; i < slideCount; ++i) {
        const int n = i + 1;
        const int rid = maxRid + n;
        sldIdLst += QStringLiteral("<p:sldId id=\"%1\" r:id=\"rId%2\"/>").arg(256 + i).arg(rid);
        addRels += QStringLiteral(
                       "<Relationship Id=\"rId%1\" "
                       "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" "
                       "Target=\"slides/slide%2.xml\"/>")
                       .arg(rid)
                       .arg(n);
        addOverrides += QStringLiteral(
                            "<Override PartName=\"/ppt/slides/slide%1.xml\" "
                            "ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>")
                            .arg(n);
    }
    sldIdLst += QStringLiteral("</p:sldIdLst>");

    // 母版本身不带幻灯片；稳妥起见清掉可能存在的旧 sldIdLst
    presXml.remove(QRegularExpression(QStringLiteral("<p:sldIdLst>.*?</p:sldIdLst>")));
    if (presXml.contains(QLatin1String("</p:sldMasterIdLst>"))) {
        presXml.replace(QLatin1String("</p:sldMasterIdLst>"),
                        QStringLiteral("</p:sldMasterIdLst>") + sldIdLst);
    } else {
        setError(error, QStringLiteral("内置 PPTX 母版缺少 sldMasterIdLst"));
        return {};
    }

    presRels.replace(QLatin1String("</Relationships>"), addRels + QStringLiteral("</Relationships>"));
    contentTypes.replace(QLatin1String("</Types>"), addOverrides + QStringLiteral("</Types>"));

    // ---- 重新打包 ----
    mz_zip_archive writer{};
    if (!mz_zip_writer_init_heap(&writer, 0, 0)) {
        setError(error, QStringLiteral("初始化 zip 写入失败"));
        return {};
    }

    const auto addPart = [&writer](const QString &name, const QByteArray &bytes) {
        return mz_zip_writer_add_mem(&writer, name.toUtf8().constData(), bytes.constData(),
                                     static_cast<size_t>(bytes.size()),
                                     MZ_DEFAULT_COMPRESSION) != MZ_FALSE;
    };

    bool ok = true;
    for (const Part &p : parts) {
        if (p.name == QLatin1String("ppt/presentation.xml")) {
            ok = ok && addPart(p.name, presXml.toUtf8());
        } else if (p.name == QLatin1String("ppt/_rels/presentation.xml.rels")) {
            ok = ok && addPart(p.name, presRels.toUtf8());
        } else if (p.name == QLatin1String("[Content_Types].xml")) {
            ok = ok && addPart(p.name, contentTypes.toUtf8());
        } else if (p.name.startsWith(QLatin1String("ppt/slides/slide"))) {
            continue;   // 母版不应该带幻灯片；带了也不照抄
        } else {
            ok = ok && addPart(p.name, p.bytes);
        }
    }

    for (int i = 0; i < slideCount && ok; ++i) {
        const QString n = QString::number(i + 1);
        ok = ok && addPart(QStringLiteral("ppt/slides/slide%1.xml").arg(n), slides.at(i));
        const QString rels = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
            "<Relationship Id=\"rId1\" "
            "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slideLayout\" "
            "Target=\"../slideLayouts/slideLayout7.xml\"/>"
            "</Relationships>");
        ok = ok && addPart(QStringLiteral("ppt/slides/_rels/slide%1.xml.rels").arg(n),
                           rels.toUtf8());
    }

    if (!ok) {
        mz_zip_writer_end(&writer);
        setError(error, QStringLiteral("写入 PPTX 部件失败"));
        return {};
    }

    void *outBuf = nullptr;
    size_t outSize = 0;
    if (!mz_zip_writer_finalize_heap_archive(&writer, &outBuf, &outSize)) {
        mz_zip_writer_end(&writer);
        setError(error, QStringLiteral("打包 PPTX 失败"));
        return {};
    }
    QByteArray output(static_cast<const char *>(outBuf), static_cast<int>(outSize));
    mz_free(outBuf);
    mz_zip_writer_end(&writer);
    return output;
}

bool buildPptxFile(const PptxDeck &deck, const QString &outPath, QString *error)
{
    if (outPath.isEmpty())
        return setError(error, QStringLiteral("输出路径为空"));

    const QByteArray bytes = buildPptxBytes(deck, error);
    if (bytes.isEmpty())
        return false;

    const QFileInfo info(outPath);
    if (!QDir().mkpath(info.absolutePath()))
        return setError(error, QStringLiteral("无法创建目录：%1").arg(info.absolutePath()));

    QSaveFile file(outPath);
    if (!file.open(QIODevice::WriteOnly))
        return setError(error, QStringLiteral("无法写入：%1").arg(outPath));
    if (file.write(bytes) != bytes.size() || !file.commit())
        return setError(error, QStringLiteral("写入失败：%1").arg(outPath));
    return true;
}
