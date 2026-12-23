# -*- coding: utf-8 -*-
"""生成《Assistant 文件管理助手 · 项目报告》PPT。

事实来源：仓库 README / docs/architecture / docs/devlog / git 历史（v0.4.1，2026-12-23）。
运行：python docs/reports/make_report.py
"""
from pathlib import Path

from lxml import etree
from pptx import Presentation
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_SHAPE
from pptx.enum.text import MSO_ANCHOR, PP_ALIGN
from pptx.oxml.ns import qn
from pptx.util import Inches, Pt

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "docs" / "reports" / "Assistant-项目报告-v0.4.1.pptx"
IMG = ROOT / "docs" / "reports" / "assets"

# ---- 配色：蓝色主强调；琥珀色只用于"未完成/未达标" ----------------------
INK = "16202B"
MUTED = "5B6B7C"
NAVY = "1F3A5F"
BLUE = "2E6DA4"
BG = "F5F8FC"
CARD = "FFFFFF"
LINE = "DCE4EE"
AMBER = "C9832B"
WARN_BG = "FFF7E8"
WARN_LINE = "F0D9AE"
WARN_INK = "7A5518"
DARK_BG = "101E30"
WHITE = "FFFFFF"

FONT = "Microsoft YaHei"
MONO = "Consolas"

prs = Presentation()
prs.slide_width = Inches(13.333)
prs.slide_height = Inches(7.5)
BLANK = prs.slide_layouts[6]
TOTAL = 28


# ---- helpers ---------------------------------------------------------------
def set_font(run, size, bold=False, color=INK, name=FONT):
    run.font.size = Pt(size)
    run.font.bold = bold
    run.font.color.rgb = RGBColor.from_string(color)
    run.font.name = name
    rPr = run._r.get_or_add_rPr()
    ea = rPr.find(qn("a:ea"))
    if ea is None:
        ea = etree.SubElement(rPr, qn("a:ea"))
    ea.set("typeface", name)


def new_slide(bg=BG):
    s = prs.slides.add_slide(BLANK)
    s.background.fill.solid()
    s.background.fill.fore_color.rgb = RGBColor.from_string(bg)
    return s


def text(slide, x, y, w, h, lines, size=12.5, color=INK, bold=False, align=PP_ALIGN.LEFT,
         anchor=MSO_ANCHOR.TOP, spacing=1.18, after=4, font=FONT, wrap=True):
    box = slide.shapes.add_textbox(Inches(x), Inches(y), Inches(w), Inches(h))
    tf = box.text_frame
    tf.word_wrap = wrap
    tf.margin_left = tf.margin_right = tf.margin_top = tf.margin_bottom = 0
    tf.vertical_anchor = anchor
    if isinstance(lines, str):
        lines = [lines]
    for i, item in enumerate(lines):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = align
        p.line_spacing = spacing
        p.space_after = Pt(after)
        if isinstance(item, list):
            if len(item) == 1 and isinstance(item[0], dict) and "runs" in item[0]:
                item = item[0]
            else:
                item = {"runs": item}
        if isinstance(item, dict):
            for t, st in item["runs"]:
                r = p.add_run()
                r.text = t
                set_font(r, st.get("size", size), st.get("bold", bold),
                         st.get("color", color), st.get("font", font))
        else:
            r = p.add_run()
            r.text = item
            set_font(r, size, bold, color, font)
    return box


def rect(slide, x, y, w, h, fill=None, line=None, radius=None, line_w=0.75, shape=MSO_SHAPE.RECTANGLE):
    if radius is not None:
        shape = MSO_SHAPE.ROUNDED_RECTANGLE
    shp = slide.shapes.add_shape(shape, Inches(x), Inches(y), Inches(w), Inches(h))
    if radius is not None:
        shp.adjustments[0] = radius
    if fill:
        shp.fill.solid()
        shp.fill.fore_color.rgb = RGBColor.from_string(fill)
    else:
        shp.fill.background()
    if line:
        shp.line.color.rgb = RGBColor.from_string(line)
        shp.line.width = Pt(line_w)
    else:
        shp.line.fill.background()
    shp.shadow.inherit = False
    return shp


def card(slide, x, y, w, h, fill=CARD, line=LINE, radius=0.06):
    """所有卡片一种样式：白底、浅灰描边、圆角。不再用彩色左边条。"""
    rect(slide, x, y, w, h, fill=fill, line=line, radius=radius)


def cwidth(s, size=10.5):
    w = 0.0
    for ch in s:
        w += 0.152 if ord(ch) > 0x2E80 else 0.082
    return w * size / 10.0 + 0.32


def chip(slide, x, y, s, size=11, fill="EEF4FB", line="D5E3F2", color=NAVY, h=0.36):
    w = cwidth(s, size)
    rect(slide, x, y, w, h, fill=fill, line=line, radius=0.5)
    text(slide, x, y, w, h, s, size=size, color=color,
         align=PP_ALIGN.CENTER, anchor=MSO_ANCHOR.MIDDLE, after=0, spacing=0.9)
    return w


def header(slide, kicker, title):
    text(slide, 0.62, 0.40, 11.9, 0.3, kicker, size=11, color=BLUE, bold=True, after=0, spacing=0.9)
    text(slide, 0.62, 0.68, 12.1, 0.6, title, size=26, color=INK, bold=True, after=0, spacing=0.95)
    rect(slide, 0.62, 1.32, 0.86, 0.06, fill=BLUE)


def footer(slide):
    num = len(prs.slides)
    rect(slide, 0.62, 7.02, 12.1, 0.008, fill=LINE)
    text(slide, 0.62, 7.10, 9.0, 0.26, "Assistant · 文件管理助手 · v0.4.1",
         size=10, color=MUTED, after=0, spacing=0.9)
    text(slide, 11.4, 7.10, 1.3, 0.26, f"{num} / {TOTAL}", size=10, color=MUTED,
         align=PP_ALIGN.RIGHT, after=0, spacing=0.9)


def picture(slide, name, x, y, w, caption=None):
    path = IMG / name
    h = w * 520.0 / 760.0
    pic = slide.shapes.add_picture(str(path), Inches(x), Inches(y), Inches(w), Inches(h))
    pic.line.color.rgb = RGBColor.from_string("2A3B4F")
    pic.line.width = Pt(1.0)
    if caption:
        text(slide, x, y + h + 0.08, w, 0.3, caption, size=11, color=MUTED,
             after=0, spacing=0.95)
    return h


def stat(slide, x, y, w, value, label, h=0.95, vsize=22, lsize=11):
    card(slide, x, y, w, h)
    text(slide, x + 0.24, y + 0.14, w - 0.36, 0.42, value, size=vsize, color=INK, bold=True,
         after=0, spacing=0.9)
    text(slide, x + 0.24, y + 0.60, w - 0.36, 0.3, label, size=lsize, color=MUTED,
         after=0, spacing=0.9)


def dtable(slide, x, y, w, cols, rows, widths, header_h=0.40, row_h=0.46, size=11.2,
           bold_first=False):
    """自绘表格（不用 PowerPoint 默认表样式）：白底卡片 + 行分隔线。"""
    body_h = row_h * len(rows)
    card(slide, x, y, w, header_h + body_h)
    # 表头
    cx = x + 0.26
    for i, col in enumerate(cols):
        text(slide, cx, y + 0.09, widths[i] - 0.1, 0.28, col, size=11, color=NAVY, bold=True,
             after=0, spacing=0.9)
        cx += widths[i]
    rect(slide, x + 0.22, y + header_h, w - 0.44, 0.008, fill=LINE)
    # 数据行
    ry = y + header_h
    for row in rows:
        cx = x + 0.26
        for i, cell in enumerate(row):
            text(slide, cx, ry + 0.06, widths[i] - 0.12, row_h - 0.1, cell, size=size, color=INK,
                 bold=(bold_first and i == 0), anchor=MSO_ANCHOR.MIDDLE, after=0, spacing=1.05)
            cx += widths[i]
        rect(slide, x + 0.22, ry + row_h, w - 0.44, 0.006, fill="EDF1F6")
        ry += row_h


def divider(no, title, subtitle, points):
    """章节分隔页：深色通栏 + 大号序号 + 本部分要点。"""
    s = new_slide(DARK_BG)
    text(s, 0.86, 1.15, 5.2, 2.2, no, size=118, color="1C334C", bold=True, after=0, spacing=0.9)
    text(s, 0.95, 3.10, 6.2, 0.4, f"PART {no}", size=13, color="7FB2E5", bold=True, after=0,
         spacing=0.9)
    text(s, 0.95, 3.50, 7.3, 0.88, title, size=38, color=WHITE, bold=True, after=0, spacing=0.95)
    text(s, 0.95, 4.55, 7.2, 0.5, subtitle, size=15, color="A9BBCD", after=0, spacing=1.05)
    text(s, 8.35, 2.52, 4.2, 0.3, "本部分内容", size=11.5, color="7FB2E5", bold=True, after=0,
         spacing=0.9)
    y = 2.98
    for p in points:
        rect(s, 8.38, y + 0.12, 0.10, 0.10, fill="7FB2E5")
        text(s, 8.66, y, 4.0, 0.44, p, size=13.2, color="C9D6E5", after=0, spacing=1.05)
        y += 0.60
    rect(s, 0.95, 6.55, 6.0, 0.01, fill="2C4863")
    text(s, 0.95, 6.70, 6.4, 0.3, "Assistant · 文件管理助手 · v0.4.1", size=10.5, color="8FA6BD",
         after=0, spacing=0.9)
    text(s, 10.3, 6.70, 2.0, 0.3, f"{len(prs.slides)} / {TOTAL}", size=10.5, color="8FA6BD",
         align=PP_ALIGN.RIGHT, after=0, spacing=0.9)
    return s


# ===========================================================================
# 1 封面
# ===========================================================================
s = new_slide(DARK_BG)
rect(s, 7.15, 0, 0.012, 7.5, fill="2C4863")
text(s, 0.9, 1.30, 6.0, 0.3, "项目报告", size=12, color="7FB2E5", bold=True, after=0, spacing=0.9)
text(s, 0.9, 1.68, 6.3, 1.9, ["Assistant", "文件管理助手"], size=40, color=WHITE, bold=True,
     after=0, spacing=1.02)
rect(s, 0.92, 3.62, 0.9, 0.06, fill="7FB2E5")
text(s, 0.9, 3.86, 6.0, 0.45, "Windows 桌面搜索与文件管理工具 · v0.4.1", size=17, color="C9D6E5",
     after=0, spacing=1.0)
text(s, 0.9, 4.45, 5.9, 0.85,
     "按 Alt+Space 搜索应用、文件和计算器，管理下载文件，同步文件夹，安装插件。",
     size=14, color="A9BBCD", after=0, spacing=1.35)

chips = ["C++20", "Qt 6 Quick", "SQLite", "214 次提交"]
cx = 0.9
for c in chips:
    cw = cwidth(c, 11)
    rect(s, cx, 5.46, cw, 0.38, fill=None, line="3E5873", radius=0.5)
    text(s, cx, 5.46, cw, 0.38, c, size=11, color="C9D6E5", align=PP_ALIGN.CENTER,
         anchor=MSO_ANCHOR.MIDDLE, after=0, spacing=0.9)
    cx += cw + 0.14

rect(s, 0.9, 6.55, 5.9, 0.01, fill="2C4863")
text(s, 0.9, 6.70, 5.9, 0.3, "GitHub：ice-tea-w/Assistant", size=11.5, color="C9D6E5",
     after=0, spacing=0.9)
text(s, 0.9, 6.70, 5.9, 0.3, "2026 年 12 月", size=11.5, color="A9BBCD",
     align=PP_ALIGN.RIGHT, after=0, spacing=0.9)

picture(s, "insight.png", 7.72, 1.55, 4.98, "v0.4.1 主面板：数据看板")

# ===========================================================================
# 2 目录
# ===========================================================================
s = new_slide()
header(s, "目录", "本报告的内容")
toc = [
    ("01", "项目简介", "定位、规模、取舍，要解决的问题与功能清单", "3–6"),
    ("02", "架构与实现", "四层结构、设计取舍、技术选型与目录结构", "7–9"),
    ("03", "主要功能", "搜索、索引、性能、下载、同步、安全、工作台、插件", "10–20"),
    ("04", "测试与文档", "测试数量、文档与打包、测试目标清单、开发问题", "21–24"),
    ("05", "已知限制与计划", "当前不足与已排定的后续工作", "25–26"),
    ("附", "关键概念", "术语解释（快照、三方差集、PathGuard 等）", "27"),
]
y = 1.62
for num, title, desc, pages in toc:
    card(s, 0.62, y, 12.1, 0.70)
    text(s, 0.92, y + 0.12, 0.8, 0.44, num, size=18, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 1.72, y + 0.16, 2.5, 0.38, title, size=14.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 4.05, y + 0.19, 7.6, 0.36, desc, size=12, color=MUTED, after=0, spacing=0.9)
    text(s, 11.5, y + 0.20, 0.95, 0.34, pages, size=10.5, color=MUTED,
         align=PP_ALIGN.RIGHT, after=0, spacing=0.9)
    y += 0.80

text(s, 0.62, 6.58, 12.1, 0.32,
     "数据来源：仓库 README、docs/architecture、docs/devlog 与 git 历史；性能数据为开发机 Release 实测；截图为当前构建。",
     size=11, color=MUTED, after=0, spacing=0.95)

# ===========================================================================
# 章节页 01
# ===========================================================================
divider("01", "项目简介", "从定位出发，说明规模、取舍和八个功能模块",
        ["项目定位与规模", "要解决的问题", "功能清单：8 个模块"])

# ===========================================================================
# 3 项目简介
# ===========================================================================
s = new_slide()
header(s, "01 · 项目简介", "项目简介")
text(s, 0.62, 1.55, 12.1, 0.85, [
    "Assistant 是一个 Windows 桌面工具，使用 C++20 与 Qt 6 Quick 编写。按 Alt+Space 可以搜索应用、文件和计算器，",
    "也可以管理下载文件、同步文件夹和安装插件。",
], size=13.2, color=INK, after=0, spacing=1.35)

text(s, 0.62, 2.52, 6.0, 0.3, "项目规模", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
stat(s, 0.62, 2.84, 2.9, "214", "次提交（2026-07-21 起）")
stat(s, 3.69, 2.84, 2.9, "211", "个源文件")
stat(s, 6.76, 2.84, 2.9, "4.5 万行", "代码")
stat(s, 9.83, 2.84, 2.89, "73 篇", "文档（含 27 篇开发日志）")

text(s, 0.62, 4.04, 8.0, 0.3, "明确不做的部分", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
trades = [
    ("不用 USN/MFT 索引", "这些机制需要管理员权限，且只支持 NTFS。项目改用 ReadDirectoryChangesW 和冷启动快照，普通权限即可运行。"),
    ("不做同步中继", "两台设备直接连接。CGNAT 或对称 NAT 环境下无法连接，这一点写在 README 的限制里。"),
    ("不把插件当沙箱", "插件在宿主进程内运行；宿主只按清单检查权限和服务注入，不提供进程级隔离。"),
]
x = 0.62
for title, desc in trades:
    card(s, x, 4.38, 3.9, 1.77)
    text(s, x + 0.28, 4.55, 3.35, 0.34, title, size=13, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 0.28, 4.96, 3.34, 1.05, desc, size=11.5, color=MUTED, after=0, spacing=1.25)
    x += 4.1

text(s, 0.62, 6.40, 12.1, 0.32,
     "测试：17 个 ctest 目标、151 个 QTest 用例；插件测试另有 914 条断言。内置 6 个插件。",
     size=11.5, color=MUTED, after=0, spacing=0.95)
footer(s)

# ===========================================================================
# 4 要解决的问题
# ===========================================================================
s = new_slide()
header(s, "01 · 项目简介", "要解决的问题")
pairs = [
    ("找文件要翻目录", "经常记不住文件放在哪里。",
     "统一搜索", "应用、文件、计算器、插件的结果合并排序；支持 :doc、ext:、size:、date: 等过滤条件。"),
    ("下载目录越来越乱", "文件移动后找不到，重复文件也不敢删。",
     "下载收件箱与去向追踪", "识别下载完成，查重并按规则归档；记录文件被移动到了哪里。"),
    ("多台电脑之间传文件", "依赖网盘或中继，速度和隐私都受限。",
     "设备直连同步", "用 6 位配对码建立连接，直接同步文件夹；冲突时保留副本。"),
    ("新功能只能改主程序", "每加一个功能都要改核心代码，再重新发布。",
     "插件市场", "插件可以提供页面、命令和搜索结果；安装、升级、启停与卸载有完整流程。"),
]
y = 1.62
for pain, painDesc, sol, solDesc in pairs:
    card(s, 0.62, y, 4.55, 1.12, fill="F0F3F8")
    text(s, 0.86, y + 0.12, 1.4, 0.26, "问题", size=10.5, color=MUTED, bold=True, after=0, spacing=0.9)
    text(s, 0.86, y + 0.38, 4.05, 0.34, pain, size=13, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 0.86, y + 0.74, 4.03, 0.3, painDesc, size=11.5, color=MUTED, after=0, spacing=0.9)
    text(s, 5.24, y + 0.38, 0.4, 0.4, "→", size=18, color=BLUE, bold=True, align=PP_ALIGN.CENTER,
         after=0, spacing=0.9)
    card(s, 5.70, y, 7.02, 1.12)
    text(s, 5.94, y + 0.12, 1.4, 0.26, "做法", size=10.5, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 5.94, y + 0.38, 6.55, 0.34, sol, size=13, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 5.94, y + 0.72, 6.54, 0.36, solDesc, size=11.2, color=MUTED, after=0, spacing=0.95)
    y += 1.26
footer(s)

# ===========================================================================
# 功能清单
# ===========================================================================
s = new_slide()
header(s, "01 · 项目简介", "功能清单")
feature_rows = [
    ("全局检索", "Alt+Space 唤醒；应用、文件、计算器、插件结果统一排序；上下键选择，回车打开",
     "ISearchProvider 与 k-way merge"),
    ("文件索引", "扫描指定根目录；新建、改名、删除约 3 秒内可见；冷启动先可查询，再后台校正",
     "句柄栈 DFS；ReadDirectoryChangesW；COW 快照"),
    ("查询语法", ":doc、:img、ext:pdf、in:downloads、size:>10mb、date:7d、-否定、短语",
     "QueryParser；过滤先于打分"),
    ("下载收件箱", "识别浏览器和 IM 的下载完成；查重、归档建议、撤销；跟踪文件去向",
     "完成判定；FileId/quickSig/fullSig；journal"),
    ("设备同步", "6 位码配对；双向差集同步；冲突保留副本；单文件直发与离线队列",
     "TLS 1.2+（Schannel）；ASYN v2；PathGuard"),
    ("插件系统", "插件提供页面、命令和搜索结果；安装、升级、启停、卸载有完整流程",
     "扩展点；服务注入；onDispose 生命周期"),
    ("工作台", "待办、笔记、剪贴板历史、数据看板、设置（主题、热键、开机启动、索引范围）",
     "每个功能独立 SQLite 库与连接"),
    ("安全中心", "审计链、备份库、保险箱、敏感文件扫描（实验）",
     "独立进程 file_guard.exe --json"),
]
dtable(s, 0.62, 1.62, 12.1, ["模块", "功能", "关键实现"], feature_rows,
       [1.75, 6.15, 3.65], header_h=0.42, row_h=0.50, size=11, bold_first=True)
text(s, 0.62, 6.18, 12.1, 0.6, [
    "所有模块共用 SQLite、Logger、ConfigManager 等基础设施；界面通过各自的 Bridge 访问能力域。",
    "另有查询语法、插件市场、PPT 生成等细节，分别见第 8–15 页。",
], size=11, color=MUTED, after=0, spacing=1.2)
footer(s)

# ===========================================================================
# 章节页 02
# ===========================================================================
divider("02", "架构与实现", "四层结构、三处设计取舍、技术选型与目录组织",
        ["四层架构与依赖方向", "三处设计取舍", "技术选型与目录结构"])

# ===========================================================================
# 5 整体架构
# ===========================================================================
s = new_slide()
header(s, "02 · 架构与实现", "整体架构")
bands = [
    ("界面层", "UI", "QML 页面：搜索浮窗、主面板、插件页面"),
    ("桥接层", "BRIDGE", "AppBridge、PanelBridge、SyncBridge、InboxBridge、PluginBridge"),
    ("能力域", "DOMAIN", "检索、文件索引、下载收件箱、设备同步、插件系统、安全"),
    ("基础设施", "INFRA", "SQLite（每个功能独立库）、Logger、ConfigManager、Win32"),
]
for i, (name, en, desc) in enumerate(bands):
    y = 1.60 + i * 1.16
    card(s, 0.62, y, 7.55, 0.92)
    text(s, 0.88, y + 0.17, 1.3, 0.36, name, size=15, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 0.88, y + 0.58, 1.3, 0.22, en, size=9, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 2.15, y + 0.25, 5.85, 0.55, desc, size=12.2, color=INK, after=0, spacing=1.05)
    if i < 3:
        text(s, 4.25, y + 0.92, 0.3, 0.26, "▼", size=8, color="9FB3C8", align=PP_ALIGN.CENTER, after=0)

text(s, 8.55, 1.58, 4.2, 0.3, "三处设计取舍", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
trades2 = [
    ("索引不用 USN/MFT", "USN 和 MFT 需要管理员权限，且只支持 NTFS。项目改用 ReadDirectoryChangesW 和冷启动快照。"),
    ("同步不做中继", "两台设备直接连接。CGNAT 或对称 NAT 环境下无法连接，这一点在 README 中注明。"),
    ("插件不做沙箱隔离", "插件在宿主进程内运行，宿主只按清单检查权限和服务注入。"),
]
y = 1.96
for title, desc in trades2:
    card(s, 8.55, y, 4.17, 1.42)
    text(s, 8.80, y + 0.15, 3.7, 0.32, title, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 8.80, y + 0.54, 3.68, 0.8, desc, size=11.3, color=MUTED, after=0, spacing=1.25)
    y += 1.54
text(s, 0.62, 6.42, 12.1, 0.32,
     "依赖方向：界面 → 桥接 → 能力域 → 基础设施。每个能力域使用自己的数据库和连接。",
     size=11.5, color=MUTED, after=0, spacing=0.95)
footer(s)

# ===========================================================================
# 6 技术选型与工程结构
# ===========================================================================
s = new_slide()
header(s, "02 · 架构与实现", "技术选型与工程结构")
text(s, 0.62, 1.58, 5.6, 0.3, "技术选型", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
stack = [
    ("语言", "C++20（MSVC，/utf-8）"),
    ("GUI", "Qt 6 Quick / QML + QuickControls2"),
    ("构建", "CMake 3.20+，Visual Studio 2022"),
    ("依赖", "vcpkg（x64-windows）：Qt6、spdlog、nlohmann_json、miniz"),
    ("存储", "SQLite（WAL），每个功能独立库、独立连接、前向迁移"),
    ("测试", "Qt Test：17 个 ctest 目标，另有 golden 与 benchmark"),
    ("打包", "Inno Setup 6，按用户安装，同一 AppId 覆盖升级"),
]
y = 1.94
for k, v in stack:
    rect(s, 0.62, y, 5.56, 0.008, fill=LINE)
    text(s, 0.62, y + 0.13, 1.0, 0.3, k, size=11.5, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 1.55, y + 0.12, 4.65, 0.52, v, size=12, color=INK, after=0, spacing=1.15)
    y += 0.66
rect(s, 0.62, y, 5.56, 0.008, fill=LINE)

text(s, 6.55, 1.58, 6.1, 0.3, "目录结构", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
rect(s, 6.55, 1.92, 6.17, 3.45, fill="12233A", radius=0.05)
tree = [
    "Assistant/",
    "├─ include/         core · database · ui · contract",
    "├─ src/             按功能分目录（plugin / sync / inbox / pptx …）",
    "├─ resources/       qml/ 页面、market/ 内置插件、templates/ 母版",
    "├─ tests/           QTest、golden、benchmark",
    "├─ docs/",
    "│   ├─ architecture/   设计文档",
    "│   ├─ devlog/         27 篇开发日志",
    "│   ├─ troubleshooting/ 问题记录",
    "│   ├─ features/       UI 预览与功能设计",
    "│   └─ reports/        本报告",
    "├─ tools/           file_guard_cpp、插件打包与市场脚本",
    "└─ installer/       Inno Setup 脚本",
]
text(s, 6.78, 2.06, 5.8, 3.2, tree, size=10.5, color="C9D6E5", font=MONO, after=0, spacing=1.26)

text(s, 6.55, 5.62, 6.17, 0.9, [
    "代码组织：界面、桥接、能力域、基础设施四层，依赖方向从上层到下层。",
    "文档目录：architecture（设计）、devlog（按日期的开发记录）、troubleshooting（问题记录）。",
], size=11.3, color=MUTED, after=0, spacing=1.25)
footer(s)

# ===========================================================================
# 章节页 03
# ===========================================================================
divider("03", "主要功能", "搜索、索引、下载、同步、安全、工作台与插件",
        ["全局搜索与文件索引", "性能数据与优化过程", "下载管理、设备同步、安全中心与工作台",
         "插件系统与 6 个内置插件"])

# ===========================================================================
# 7 全局搜索
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "全局搜索")
flow = [("Alt+Space", "打开搜索窗口"), ("QueryParser", "自由词、-否定、短语"),
        ("Providers", "内置 · 计算器 · 文件 · 插件"), ("k-way merge", "score 降序，同分看优先级"),
        ("结果列表", "↑↓ 选择，Enter 打开")]
x = 0.62
for i, (t_, d_) in enumerate(flow):
    card(s, x, 1.60, 2.2, 1.06)
    text(s, x + 0.20, 1.73, 1.95, 0.32, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 0.20, 2.08, 1.92, 0.48, d_, size=10.5, color=MUTED, after=0, spacing=1.1)
    if i < 4:
        text(s, x + 2.19, 1.95, 0.29, 0.3, "›", size=15, color="9FB3C8", bold=True,
             align=PP_ALIGN.CENTER, after=0)
    x += 2.47

text(s, 0.62, 3.00, 6.0, 0.3, "查询语法", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
chips = [":doc", ":img", "ext:pdf", "in:downloads", "size:>10mb", "date:7d", "-草稿", "\"完整短语\""]
cx = 0.62
for c in chips:
    w = chip(s, cx, 3.38, c, size=11)
    cx += w + 0.12

points = [
    ("先过滤，再打分", "带过滤条件时先缩小范围；只输入过滤条件时，按修改时间列出最近文件。"),
    ("每个来源自截", "每个来源最多返回 20 条，合并后最多 50 条，来源增加时查询时间不会明显上升。"),
    ("插件可注册搜索源", "调用 host.addSearchProvider 注册 query(text, limit)；结果类型可以是 plugin、url 或 file。"),
]
y = 4.28
for t_, d_ in points:
    card(s, 0.62, y, 12.1, 0.78)
    text(s, 0.88, y + 0.15, 2.6, 0.32, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 3.35, y + 0.13, 9.1, 0.5, d_, size=11.5, color=MUTED, after=0, spacing=1.05)
    y += 0.88
footer(s)

# ===========================================================================
# 8 文件索引
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "文件索引")
text(s, 0.62, 1.58, 6.4, 0.3, "索引与查询流程", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
steps = [
    ("扫描", "Win32 FindFirstFileExW 深度优先；不跟随 junction，跳过排除目录。"),
    ("快照", "不可变只读快照，通过 COW 发布；查询时不加锁。"),
    ("查询", "先过滤再打分，取前 K 条；打分包括前缀、词边界、包含和有界编辑距离。"),
    ("增量", "ReadDirectoryChangesW（OVERLAPPED）；60 ms 合并；溢出或大批量时全量重扫。"),
    ("冷启动", "先读 SQLite 快照，再后台校正；目录 mtime 24 小时内未变则跳过扫描。"),
]
y = 1.94
for t_, d_ in steps:
    card(s, 0.62, y, 6.55, 0.82)
    text(s, 0.88, y + 0.11, 1.05, 0.3, t_, size=12.2, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 1.85, y + 0.10, 5.2, 0.64, d_, size=11.2, color=MUTED, after=0, spacing=1.08)
    y += 0.94

text(s, 7.55, 1.58, 5.1, 0.3, "性能数据（Release，NVMe SSD）", size=12.5, color=INK, bold=True,
     after=0, spacing=0.9)
metrics = [
    ("31,845", "文件全量扫描 459–502 ms（约 6.7 万文件/秒）"),
    ("265 ms", "冷启动可查询（32,953 条索引）"),
    ("77–81 ms", "20 万条索引，1–3 个字符查询 P50"),
    ("0 次", "24 小时内第二次启动的目录枚举次数"),
]
for i, (v, l) in enumerate(metrics):
    yy = 1.94 + i * 0.95
    card(s, 7.55, yy, 5.17, 0.84)
    text(s, 7.82, yy + 0.12, 1.95, 0.4, v, size=18, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 9.72, yy + 0.14, 2.9, 0.58, l, size=11, color=MUTED, after=0, spacing=1.1)

card(s, 7.55, 5.96, 5.17, 0.86, fill=WARN_BG, line=WARN_LINE)
text(s, 7.82, 6.10, 4.75, 0.6,
     "20 万条查询的 3 ms 目标尚未达到；方案（位图预筛与目录字典编码）已设计，未实现。",
     size=11, color=WARN_INK, after=0, spacing=1.15)
footer(s)

# ===========================================================================
# 性能数据与优化过程
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "性能数据与优化过程")
text(s, 0.62, 1.58, 6.3, 0.3, "20 万条索引，1–3 个字符查询 P50（毫秒）", size=12.5, color=INK,
     bold=True, after=0, spacing=0.9)
card(s, 0.62, 1.95, 6.1, 2.55)
perf_rows = [
    ("旧版（2026-09）", 275, "275"),
    ("评分引擎 A4", 35.4, "35.4"),
    ("当前（含治理字段）", 78, "77–81"),
    ("目标", 3, "3"),
]
ry = 2.10
for label, value, shown in perf_rows:
    color = AMBER if label == "目标" else BLUE
    text(s, 0.86, ry + 0.01, 2.2, 0.3, label, size=11.2, color=INK, after=0, spacing=0.9)
    bar_w = max(2.15 * value / 275.0, 0.07)
    rect(s, 3.12, ry + 0.06, bar_w, 0.22, fill=color)
    text(s, 5.32, ry - 0.01, 1.0, 0.32, shown, size=11.5, color=INK, bold=True,
         align=PP_ALIGN.RIGHT, after=0, spacing=0.9)
    ry += 0.56
text(s, 0.62, 4.60, 6.1, 0.55, [
    "数据来自 docs/devlog 2026-10-16 与 2026-11-19：条件为 20 万条、1–3 个字符、Release、NVMe SSD。",
    "条形按线性刻度；当前约 78 ms，目标是 3 ms，差距约 26 倍。",
], size=10.5, color=MUTED, after=0, spacing=1.15)

text(s, 0.62, 5.32, 6.0, 0.3, "用到的优化", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
opt = [
    "过滤先于打分；只带过滤条件时，按修改时间列出最近文件。",
    "top-K 最小堆，避免对全部结果排序；每个来源只取前 20 条。",
    "句柄栈 DFS 与目录剪枝；目录 mtime 24 小时闸门；冷启动先发布 SQLite 快照。",
]
oy = 5.66
for item in opt:
    text(s, 0.62, oy, 0.25, 0.3, "•", size=14, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 0.90, oy + 0.01, 5.95, 0.34, item, size=11.2, color=INK, after=0, spacing=1.05)
    oy += 0.38

perf_stats = [
    ("31,845", "全量扫描 459–502 ms（约 6.7 万文件/秒）"),
    ("265 ms", "冷启动可查询（32,953 条索引）"),
    ("0 次", "24 小时内第二次启动的目录枚举（6,679 条时）"),
]
for i, (v, l) in enumerate(perf_stats):
    yy = 1.95 + i * 0.96
    card(s, 7.0, yy, 5.72, 0.86)
    text(s, 7.26, yy + 0.12, 1.85, 0.4, v, size=18, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 9.08, yy + 0.15, 3.4, 0.55, l, size=11, color=MUTED, after=0, spacing=1.12)

card(s, 7.0, 4.90, 5.72, 0.82)
text(s, 7.26, 5.02, 5.2, 0.6, "测量条件：Release 构建，NVMe SSD；数字取自 README 与 docs/devlog。",
     size=11, color=MUTED, after=0, spacing=1.12)
card(s, 7.0, 5.88, 5.72, 0.9, fill=WARN_BG, line=WARN_LINE)
text(s, 7.26, 6.00, 5.2, 0.64,
     "3 ms 目标尚未达到；方案（位图预筛与目录字典编码）已设计，未实现。",
     size=11, color=WARN_INK, after=0, spacing=1.15)
footer(s)

# ===========================================================================
# 9 下载管理
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "下载管理与文件追踪")
steps2 = [
    ("判定完成", "临时后缀、稳定期、独占打开检测三项确认下载结束。"),
    ("接管", "移动到收件箱，记录 FileId 和 quickSig。"),
    ("查重与规则", "quickSig 判重；规则按类型或大小给出建议、移动或跳过。"),
    ("记录与撤销", "journal 记录 intent 和 done，启动时核对；自动归档可撤销。"),
    ("追踪去向", "同卷用 FileId，跨卷用 size+mtime+quickSig；支持多级移动链和离线反查。"),
]
y = 1.60
for t_, d_ in steps2:
    card(s, 0.62, y, 6.05, 0.78)
    text(s, 0.86, y + 0.12, 1.25, 0.3, t_, size=12, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 2.02, y + 0.10, 4.45, 0.62, d_, size=11.2, color=MUTED, after=0, spacing=1.08)
    y += 0.87

rect(s, 0.62, 6.02, 6.05, 0.01, fill=LINE)
text(s, 0.62, 6.14, 6.05, 0.7, [
    [{"runs": [("删除只走回收站", {"bold": True, "color": INK}),
               ("（SHFileOperationW + FOF_ALLOWUNDO）。界面没有删除按钮；自动归档可以撤销，查重时只能打开原件或保留两份。",
                {"color": MUTED})]}],
], size=11, after=0, spacing=1.2)

picture(s, "downloads.png", 6.95, 1.60, 5.75,
        "最近下载页面（本机暂无下载记录，显示空状态）")
footer(s)

# ===========================================================================
# 示例：一个下载文件的处理过程
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "示例：一个下载文件的处理过程")
text(s, 0.62, 1.55, 6.3, 0.3, "以「年度报告.pdf」为例，流程与当前实现一致；记录会显示在「最近下载」。",
     size=11, color=MUTED, after=0, spacing=0.95)
steps_example = [
    ("检测与判定", "下载目录出现「年度报告.pdf.crdownload」时暂不处理；后缀消失、文件稳定且能独占打开后，判定完成。"),
    ("接管与记录", "移动到收件箱，记录 FileId 与 quickSig；journal 先写 intent，完成后再写 done。"),
    ("查重", "用 quickSig 比对已有记录；没有重复就不生成 dup_of，有重复只提示，不自动删除。"),
    ("规则与撤销", "命中「文档」规则，建议归档到 文档/报告/2026；开启自动归档则直接移动，之后可在「最近下载」撤销。"),
    ("追踪", "文件被手动移到别处后：同卷用 FileId，跨卷用 size+mtime+quickSig 重新定位；找不到时标记待定位。"),
]
rect(s, 1.04, 2.02, 0.03, 3.72, fill=LINE)
sy = 1.96
for i, (t_, d_) in enumerate(steps_example):
    rect(s, 0.965, sy + 0.12, 0.17, 0.17, fill=BLUE, radius=0.5)
    text(s, 1.36, sy + 0.02, 4.9, 0.32, f"{i + 1}. {t_}", size=12.2, color=INK, bold=True, after=0,
         spacing=0.9)
    text(s, 1.36, sy + 0.38, 4.95, 0.64, d_, size=11.1, color=MUTED, after=0, spacing=1.1)
    sy += 0.88
text(s, 0.62, 6.64, 6.3, 0.28, "示例仅说明流程；实际界面与按钮以当前构建为准。", size=10.5, color=MUTED,
     after=0, spacing=0.9)

card(s, 6.55, 1.58, 6.17, 1.52)
text(s, 6.80, 1.70, 5.4, 0.3, "记录了什么", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
text(s, 6.80, 2.08, 5.65, 0.9, [
    "FileId 用于同卷定位；quickSig 取首尾 64 KB 指纹；fullSig 是查重裁决时才计算的全量 SHA-256。",
    "journal 记录 intent 与 done，用于启动时核对和撤销。",
], size=11, color=MUTED, after=0, spacing=1.18)

card(s, 6.55, 3.24, 6.17, 1.62)
text(s, 6.80, 3.36, 5.4, 0.3, "界面上的位置", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
text(s, 6.80, 3.74, 5.65, 1.0, [
    "「最近下载」分为待整理、已移出、全部；操作有打开、定位、撤销、归档建议。",
    "自动归档默认关闭，开启后规则命中才会直接移动；规则在设置页编辑。",
    "IM 接收目录默认关闭，需要在设置页确认目录后才会监听。",
], size=11, color=MUTED, after=0, spacing=1.12)

card(s, 6.55, 5.00, 6.17, 1.55, fill=WARN_BG, line=WARN_LINE)
text(s, 6.80, 5.12, 5.4, 0.3, "边界", size=12.5, color=WARN_INK, bold=True, after=0, spacing=0.9)
text(s, 6.80, 5.50, 5.65, 0.95, [
    "界面没有删除按钮；删除只走回收站（SHFileOperationW + FOF_ALLOWUNDO）。",
    "「撤销」只撤销本应用 journal 记录过的自动归档；用户手动移走的文件不会被还原。",
], size=11, color=WARN_INK, after=0, spacing=1.15)
footer(s)

# ===========================================================================
# 10 设备同步
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "设备同步")
flow2 = [
    ("配对", "输入 6 位码，生成 RSA-2048 自签身份。"),
    ("连接", "TLS 1.2+（Schannel），按指纹固定主机；应用层挑战应答 HMAC。"),
    ("协议", "ASYN v2 帧，支持列表分页、获取、上传、删除。"),
    ("同步", "比较本地、上次基线和对方清单，执行差集动作；冲突时保留副本。"),
    ("保护", "PathGuard 检查路径；同一 IP 连续 5 次认证失败后锁定 60 秒。"),
]
y = 1.60
for t_, d_ in flow2:
    card(s, 0.62, y, 6.05, 0.78)
    text(s, 0.86, y + 0.12, 1.15, 0.3, t_, size=12, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 1.92, y + 0.10, 4.55, 0.62, d_, size=11.2, color=MUTED, after=0, spacing=1.08)
    y += 0.87

rect(s, 0.62, 6.02, 6.05, 0.01, fill=LINE)
text(s, 0.62, 6.14, 6.05, 0.7, [
    [{"runs": [("支持双向主动同步", {"bold": True, "color": INK}),
               ("、单文件直发和离线队列。不做中继，因此 CGNAT 或对称 NAT 环境下无法连接。",
                {"color": MUTED})]}],
], size=11, after=0, spacing=1.2)

picture(s, "sync.png", 6.95, 1.60, 5.75, "设备同步页面：配对入口与连接状态")
footer(s)

# ===========================================================================
# 11 安全中心
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "安全中心")
picture(s, "security.png", 0.62, 1.62, 5.6, "安全中心页面（模块未初始化时的状态）")
features = [
    ("审计链", "记录文件操作与安全事件，可以查看历史。"),
    ("备份库", "文件被操作前保存副本，可以恢复。"),
    ("保险箱", "第一版只承诺静态加密。"),
    ("敏感文件扫描", "实验功能，只作提示，不自动处理。"),
]
y = 1.62
for t_, d_ in features:
    card(s, 6.55, y, 6.17, 0.86)
    text(s, 6.80, y + 0.13, 1.9, 0.32, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 6.80, y + 0.49, 5.6, 0.32, d_, size=11.3, color=MUTED, after=0, spacing=1.0)
    y += 0.96

card(s, 6.55, 5.55, 6.17, 1.32)
text(s, 6.80, 5.70, 5.7, 1.05, [
    "安全功能由独立程序 file_guard.exe 提供，主程序通过 --json 调用。",
    "模块缺失时，界面只读显示，程序仍可正常启动。",
    "策略库（security.db）和文件操作网关尚未实现。",
], size=11.3, color=MUTED, after=0, spacing=1.25)
footer(s)

# ===========================================================================
# 工作台与其他页面
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "工作台与其他页面")
picture(s, "todo.png", 0.62, 1.62, 5.4, "待办页面（当前构建，空状态）")
work_cards = [
    ("待办", "完成项自动划去并置底，数据保存在 todo.db。"),
    ("记事本", "新建、编辑、删除；数据保存在 notes.db。"),
    ("剪贴板", "监听系统剪贴板，相同内容去重；显示相对时间。"),
    ("数据看板", "存储容量、下载量、活跃度、文件类型分布。"),
    ("设置", "主题、热键捕获、开机启动、索引范围、下载规则。"),
    ("托盘与热键", "Alt+Space 唤起搜索；托盘菜单打开主面板。"),
]
for i, (t_, d_) in enumerate(work_cards):
    col = i % 2
    row = i // 2
    x = 6.35 + col * 3.25
    y = 1.62 + row * 1.35
    card(s, x, y, 3.0, 1.2)
    text(s, x + 0.24, y + 0.14, 2.5, 0.3, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 0.24, y + 0.52, 2.52, 0.62, d_, size=11, color=MUTED, after=0, spacing=1.15)
text(s, 0.62, 5.95, 6.3, 0.6, [
    "待办与记事本使用独立数据库，重启后保留；剪贴板历史按内容去重。",
], size=11, color=MUTED, after=0, spacing=1.15)
text(s, 6.35, 5.72, 6.37, 0.8, [
    "左侧导航分组固定：工作台（待办、记事本、剪贴板）、效率（最近下载、设备同步、",
    "数据看板、安全防护、插件市场）。插件页排在列表末尾。",
], size=11, color=MUTED, after=0, spacing=1.2)
footer(s)

# ===========================================================================
# 12 插件系统
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "插件系统与插件市场")
text(s, 0.62, 1.58, 6.0, 0.3, "插件 API v2 的三个机制", size=12.5, color=INK, bold=True, after=0,
     spacing=0.9)
mech = [
    ("扩展点", "nav.pages、commands、search.providers；注册后返回句柄，可以单独撤销。"),
    ("服务注入", "settings、notify、logger、open、clipboard、sound、pptx；inject 中列出的服务缺失时拒绝启用。"),
    ("生命周期", "注册句柄由宿主统一回收；onDispose 在停用或卸载时按逆序执行。"),
]
y = 1.94
for t_, d_ in mech:
    card(s, 0.62, y, 6.05, 0.94)
    text(s, 0.86, y + 0.14, 1.5, 0.32, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 2.10, y + 0.12, 4.4, 0.74, d_, size=11, color=MUTED, after=0, spacing=1.1)
    y += 1.02

text(s, 0.62, 4.98, 6.0, 0.3, "安装流程", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
text(s, 0.62, 5.34, 6.05, 0.7, [
    "inspect → download → 校验 sha256 → extract → validate → commit → enable",
    "解压前检查 zip-slip；校验清单和接口版本；失败会清理临时文件；升级保留 data/ 和启用状态。",
], size=11, color=MUTED, after=0, spacing=1.25)

text(s, 0.62, 6.16, 6.05, 0.55, [
    [{"runs": [("内置插件：", {"bold": True, "color": INK}),
               ("文本工具、颜色工具、单位换算、番茄钟、大纲转 PPT、答辩 PPT。", {"color": MUTED})]}],
], size=11.2, after=0, spacing=1.15)

picture(s, "plugins.png", 6.95, 1.60, 5.75, "插件市场页面：已安装、可安装、更新与启停")
footer(s)

# ===========================================================================
# 内置插件一览
# ===========================================================================
s = new_slide()
header(s, "03 · 主要功能", "内置插件一览")
builtin_rows = [
    ("文本工具 1.2", "大小写、行处理、URL/Base64/HTML 编解码、命名转换；统计与复制",
     "commands 扩展点；clipboard 服务"),
    ("颜色工具 1.2", "HEX/RGB/HSL/HSV/CMYK 互转；配色建议；最近颜色；搜索框输入 #rrggbb",
     "clipboard 服务；search.providers 扩展点"),
    ("单位换算 1.1", "长度、重量、温度、数据量、面积、体积、速度、时间 8 类互转；复制结果",
     "clipboard 服务；设置持久化"),
    ("番茄钟 1.3", "专注、短休息、长休息循环；今日统计；自定义提示音和音乐",
     "sound 服务；onDispose 生命周期"),
    ("大纲转 PPT 1.0", "提纲文本（# 页、## 章节、- 要点）生成封面、章节页和要点页；4 套主题",
     "pptx 服务（需要 fs.write）"),
    ("答辩 PPT 1.0", "填写题目、汇报人和结构，生成目录、章节页、要点页和致谢",
     "pptx 服务（需要 fs.write）"),
]
dtable(s, 0.62, 1.62, 12.1, ["插件", "功能", "用到的接口"], builtin_rows,
       [2.0, 6.2, 3.35], header_h=0.42, row_h=0.66, size=11, bold_first=True)
text(s, 0.62, 6.18, 12.1, 0.6, [
    "插件 API 版本为 2。清单用 permissions 声明权限、inject 声明需要的服务；升级时保留 data/ 和启用状态。",
    "源码在 examples/ 目录，可以用 tools/plugin-pack.ps1 打包后分发；表中为 2026-12-23 的版本。",
], size=11, color=MUTED, after=0, spacing=1.2)
footer(s)

# ===========================================================================
# 章节页 04
# ===========================================================================
divider("04", "测试与文档", "测试数量、文档、测试目标清单，以及开发中遇到的问题",
        ["17 个 ctest 目标与 151 个 QTest 用例", "文档、打包与复现方式", "测试目标清单", "开发中遇到的问题"])

# ===========================================================================
# 13 测试与文档
# ===========================================================================
s = new_slide()
header(s, "04 · 测试与文档", "测试与文档")
stats = [("17", "ctest 目标"), ("151", "QTest 用例"), ("914", "插件断言"),
         ("73", "篇 Markdown 文档"), ("27", "篇开发日志")]
x = 0.62
for v, l in stats:
    stat(s, x, 1.60, 2.34, v, l)
    x += 2.44

quality = [
    ("性能基准与 golden 对比", "assistant_bench 可以复现性能数据；CI 运行全部测试，net_tls 因已知问题排除。"),
    ("数据库迁移", "每个功能使用独立的 SQLite 库和连接；PRAGMA user_version 做前向迁移。"),
    ("错误码", "清单错误、校验失败、服务缺失都有固定错误码；插件启用失败时显示具体原因。"),
    ("打包", "deploy 解析 DLL 依赖并生成 qt.conf；Inno Setup 按用户安装，同一 AppId 覆盖升级。"),
]
y = 2.86
for t_, d_ in quality:
    card(s, 0.62, y, 12.1, 0.82)
    text(s, 0.88, y + 0.15, 2.9, 0.32, t_, size=12.2, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 3.75, y + 0.13, 8.7, 0.56, d_, size=11.3, color=MUTED, after=0, spacing=1.05)
    y += 0.92

text(s, 0.62, 6.50, 12.1, 0.32,
     "复现：见 README「测试」一节；插件测试需单独构建 tests 目录，运行 assistant_core_tests。",
     size=11, color=MUTED, after=0, spacing=0.95)
footer(s)

# ===========================================================================
# 测试目标清单
# ===========================================================================
s = new_slide()
header(s, "04 · 测试与文档", "测试目标清单")
test_rows = [
    ("性能与索引", "golden_file_index、a3_migrate、a3_prune、index_incremental",
     "扫描与快照、数据库迁移、目录剪枝、增量一致性"),
    ("检索与治理", "search_providers、file_governance", "多来源合并、种类过滤与排除规则、查询语法"),
    ("下载收件箱", "download_box", "完成判定、查重、规则、追踪、撤销"),
    ("同步与网络", "sync_unit、watch_unit、net_protocol、net_identity、net_tls、net_auth、net_server、net_transport、net_engine",
     "差集引擎、事件源、帧协议、身份、TLS、认证、服务端、传输、端到端"),
    ("账号", "account_client", "账号客户端（AccountClient）的登录与会话"),
]
dtable(s, 0.62, 1.62, 12.1, ["分组", "ctest 目标", "覆盖内容"], test_rows,
       [1.55, 7.0, 2.85], header_h=0.42, row_h=0.68, size=10.8, bold_first=True)
text(s, 0.62, 5.60, 12.1, 0.8, [
    "共 17 个目标。net_tls 在 Qt 6.11.1 / Schannel 下有一条断言失败，CI 中排除；其余 16 个目标通过。",
    "另有插件核心单测（914 条断言）不在 ctest 中：需单独构建 tests 目录，再运行 assistant_core_tests。",
    "golden_file_index 与 a3_* 属于数据与性能类测试，其余为功能测试。",
], size=11, color=MUTED, after=0, spacing=1.18)
footer(s)

# ===========================================================================
# 开发中遇到的问题
# ===========================================================================
s = new_slide()
header(s, "04 · 测试与文档", "开发中遇到的问题")
problems = [
    ("索引进入 junction 目录", "QDir::NoSymLinks 挡不住 Windows junction。项目改为自行遍历并检测 junction，对目录做剪枝。",
     "结果：不再进入链接目录，避免重复索引。"),
    ("UNC 路径的 stat 卡住界面", "对不可达的共享路径调用一次 QFileInfo::exists，实测耗时 42 秒。共享目录的 stat 和轮询移到工作线程。",
     "结果：界面不再因为共享路径不可达而卡住。"),
    ("目录 mtime 用秒不够", "秒级截断会把同一秒内的增删判成没变。改为保存 FILETIME tick（100ns），并加 24 小时闸门。",
     "结果：同一秒内的改动也能被识别。"),
    ("任意截断漏文件", "索引曾有 2 万条上限，Documents 和 Downloads 被截掉。去掉上限后实测 31,845 条。",
     "结果：Documents 和 Downloads 恢复正常索引。"),
]
for i, (t_, d_, r_) in enumerate(problems):
    col = i % 2
    row = i // 2
    x = 0.62 + col * 6.08
    y = 1.62 + row * 2.05
    card(s, x, y, 5.9, 1.9)
    text(s, x + 0.28, y + 0.18, 1.0, 0.3, f"0{i + 1}", size=12, color=BLUE, bold=True, after=0,
         spacing=0.9)
    text(s, x + 0.86, y + 0.16, 4.8, 0.34, t_, size=12.5, color=INK, bold=True, after=0,
         spacing=0.9)
    text(s, x + 0.28, y + 0.68, 5.35, 0.66, d_, size=11.3, color=MUTED, after=0, spacing=1.25)
    text(s, x + 0.28, y + 1.42, 5.35, 0.3, r_, size=11.3, color=INK, after=0, spacing=1.0)
text(s, 0.62, 5.95, 12.1, 0.62, [
    "另外，QML 引擎按文件路径缓存已编译的组件，插件更新后需要重启才能看到新页面；这一点写进了插件文档。",
    "以上问题和处理过程记录在 docs/devlog 与 docs/troubleshooting 中。",
], size=11, color=MUTED, after=0, spacing=1.2)
footer(s)

# ===========================================================================
# 章节页 05
# ===========================================================================
divider("05", "已知限制与计划", "当前的限制，以及后续要做的几件事",
        ["已支持与未支持的边界", "里程碑与后续工作", "附录：关键概念"])

# ===========================================================================
# 14 已知限制与后续计划
# ===========================================================================
s = new_slide()
header(s, "05 · 已知限制与计划", "已知限制与后续计划")
text(s, 0.62, 1.58, 5.8, 0.3, "已知限制", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
limits = [
    "只支持 Windows 10/11 x64；Qt 6 与 vcpkg 构建链偏重。",
    "安装包未签名；自动更新、崩溃报告（Crashpad）未接。",
    "插件在进程内运行，不是安全沙箱。",
    "设备同步不做中继，CGNAT 或对称 NAT 环境连不上。",
    "20 万条查询 P50 为 77–81 ms，距 3 ms 目标还有差距。",
    "安全策略库与文件操作网关尚未实现。",
]
y = 1.96
for item in limits:
    text(s, 0.62, y, 0.25, 0.3, "•", size=14, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 0.92, y + 0.02, 5.5, 0.4, item, size=11.8, color=INK, after=0, spacing=1.1)
    y += 0.68

text(s, 6.95, 1.58, 5.8, 0.3, "里程碑与后续工作", size=12.5, color=INK, bold=True, after=0, spacing=0.9)
milestones = [
    ("2026-07", "项目开始：窗口与编译环境"),
    ("v0.2.0", "搜索、计算器、应用启动器、文件搜索"),
    ("v0.3.0", "主面板、待办、笔记、剪贴板、设置"),
    ("v0.4.0", "文件子系统：索引、治理、收件箱"),
    ("v0.4.1", "同步页重构，支持双向主动同步"),
    ("2026-12", "插件市场，新增 sound / search / pptx 能力"),
    ("下一步", "A6b 性能、A7b 收尾、A8 拼音首字母、安全策略库"),
]
y = 1.96
rect(s, 7.10, y + 0.08, 0.03, 4.35, fill=LINE)
for i, (when, what) in enumerate(milestones):
    done = i < 6
    rect(s, 7.035, y + 0.11, 0.16, 0.16, fill=BLUE if done else AMBER, radius=0.5)
    text(s, 7.36, y, 1.05, 0.28, when, size=11, color=BLUE if done else AMBER, bold=True,
         after=0, spacing=0.9)
    text(s, 8.40, y, 4.3, 0.46, what, size=11.3, color=INK, after=0, spacing=1.1)
    y += 0.66
text(s, 6.95, 6.40, 5.8, 0.3, "A5–A8 是文件子系统内部的阶段编号。", size=10.5, color=MUTED,
     after=0, spacing=0.9)
footer(s)

# ===========================================================================
# 附录 · 关键概念
# ===========================================================================
s = new_slide()
header(s, "附录", "关键概念")
terms = [
    ("COW 快照", "查询拿一份只读快照；扫描完成后整体替换，查询过程不加锁。"),
    ("k-way merge", "每个来源先返回自己排序好的前 N 条，再合并取全局前 50 条。"),
    ("FileId / quickSig / fullSig", "同卷用 FileId；quickSig 取首尾 64 KB 指纹；fullSig 为全量 SHA-256。"),
    ("三方差集", "对比本地现状、上次基线与对端清单，决定新增、更新或删除。"),
    ("journal", "下载收件箱的操作记录（intent / done），用于启动时核对与撤销。"),
    ("PathGuard", "同步前的路径检查，拦截 ..、Windows 保留名和 junction 解引用后的越界。"),
    ("ASYN v2", "设备同步使用的帧格式，承载列表、获取、上传、删除。"),
    ("目录 mtime 闸门", "24 小时内目录未变化时跳过再次扫描，减少启动开销。"),
]
for col in range(2):
    x = 0.62 + col * 6.13
    card(s, x, 1.62, 5.95, 4.55)
    for i in range(4):
        t_, d_ = terms[col * 4 + i]
        y = 1.80 + i * 1.08
        text(s, x + 0.30, y, 5.35, 0.32, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
        text(s, x + 0.30, y + 0.38, 5.35, 0.62, d_, size=11.2, color=MUTED, after=0, spacing=1.2)
text(s, 0.62, 6.36, 12.1, 0.5, [
    "这些术语在 docs/architecture 与源码注释中都有说明；对应的实现位于 src/core 与 src/database。",
], size=11, color=MUTED, after=0, spacing=1.15)
footer(s)

# ===========================================================================
# 15 结束
# ===========================================================================
s = new_slide(DARK_BG)
rect(s, 0, 0, 13.333, 0.08, fill="2E6DA4")
text(s, 0.9, 2.35, 8.0, 0.9, "谢谢", size=46, color=WHITE, bold=True, after=0, spacing=0.95)
text(s, 0.9, 3.45, 8.0, 0.45, "欢迎提问与交流", size=16, color="C9D6E5", after=0, spacing=1.0)
rect(s, 0.9, 5.80, 7.4, 0.01, fill="2C4863")
text(s, 0.9, 5.98, 8.0, 0.3, "GitHub：ice-tea-w/Assistant", size=11.5, color="C9D6E5",
     after=0, spacing=0.9)
text(s, 0.9, 5.98, 7.4, 0.3, "2026 年 12 月 · v0.4.1", size=11, color="A9BBCD",
     align=PP_ALIGN.RIGHT, after=0, spacing=0.9)

OUT.parent.mkdir(parents=True, exist_ok=True)
prs.save(OUT)
print(f"saved {OUT} ({OUT.stat().st_size} bytes), slides={len(prs.slides)}")
