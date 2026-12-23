# -*- coding: utf-8 -*-
"""生成《Assistant 文件管理助手 · 项目报告》PPT。

事实来源：仓库 README / docs/architecture / docs/devlog / git 历史（2026-12-23，v0.4.1）。
运行：python make_report.py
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

# ---- palette ---------------------------------------------------------------
INK = "16202B"
MUTED = "5B6B7C"
NAVY = "1F3A5F"
BLUE = "2E6DA4"
BLUE_D = "1E4E7A"
BG = "F5F8FC"
CARD = "FFFFFF"
LINE = "DCE4EE"
GREEN = "3F8F5C"
AMBER = "C9832B"
RED = "B54B3F"
DARK_BG = "101E30"
DARK_BG2 = "16293F"
WHITE = "FFFFFF"

FONT = "Microsoft YaHei"
MONO = "Consolas"

prs = Presentation()
prs.slide_width = Inches(13.333)
prs.slide_height = Inches(7.5)
BLANK = prs.slide_layouts[6]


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


def text(slide, x, y, w, h, lines, size=12, color=INK, bold=False, align=PP_ALIGN.LEFT,
         anchor=MSO_ANCHOR.TOP, spacing=1.15, after=4, font=FONT, wrap=True):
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
            # 允许 [[{"runs": [...]}]] 这种「一段一个元素」的写法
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


def card(slide, x, y, w, h, fill=CARD, line=LINE, accent=None, accent_w=0.055, radius=0.08):
    rect(slide, x, y, w, h, fill=fill, line=line, radius=radius)
    if accent:
        rect(slide, x + 0.0, y + 0.12, accent_w, h - 0.24, fill=accent, radius=0.5)


def cwidth(s, size=10.5):
    w = 0.0
    for ch in s:
        w += 0.152 if ord(ch) > 0x2E80 else 0.082
    return w * size / 10.0 + 0.32


def chip(slide, x, y, s, size=10.5, fill=CARD, line=LINE, color=INK, bold=False, h=0.34, accent=None):
    w = cwidth(s, size)
    if accent:
        fill, line, color = accent, accent, WHITE
    rect(slide, x, y, w, h, fill=fill, line=line, radius=0.5)
    text(slide, x, y, w, h, s, size=size, color=color, bold=bold,
         align=PP_ALIGN.CENTER, anchor=MSO_ANCHOR.MIDDLE, after=0, spacing=0.9)
    return w


def header(slide, kicker, title):
    text(slide, 0.62, 0.40, 11.8, 0.28, kicker, size=10, color=BLUE, bold=True, after=0, spacing=0.9)
    text(slide, 0.62, 0.66, 12.1, 0.58, title, size=25, color=INK, bold=True, after=0, spacing=0.95)
    rect(slide, 0.62, 1.30, 0.78, 0.055, fill=BLUE)


def footer(slide, num):
    rect(slide, 0.62, 7.02, 12.1, 0.008, fill=LINE)
    text(slide, 0.62, 7.10, 9.0, 0.24, "Assistant · 文件管理助手 · v0.4.1 · 项目报告",
         size=9, color=MUTED, after=0, spacing=0.9)
    text(slide, 11.7, 7.10, 1.0, 0.24, f"{num:02d} / 15", size=9, color=MUTED,
         align=PP_ALIGN.RIGHT, after=0, spacing=0.9)


def picture(slide, name, x, y, w, caption=None):
    path = IMG / name
    h = w * 520.0 / 760.0
    pic = slide.shapes.add_picture(str(path), Inches(x), Inches(y), Inches(w), Inches(h))
    pic.line.color.rgb = RGBColor.from_string("2A3B4F")
    pic.line.width = Pt(1.0)
    if caption:
        rect(slide, x, y + h + 0.10, 0.16, 0.10, fill=BLUE)
        text(slide, x + 0.24, y + h + 0.05, w - 0.24, 0.26, caption, size=9.5, color=MUTED,
             after=0, spacing=0.9)
    return h


def stat(slide, x, y, w, value, label, accent=BLUE, compact=False):
    if compact:
        card(slide, x, y, w, 0.62, accent=accent)
        text(slide, x + 0.20, y + 0.08, w - 0.3, 0.32, value, size=17, color=INK, bold=True,
             after=0, spacing=0.9)
        text(slide, x + 0.20, y + 0.37, w - 0.3, 0.22, label, size=8.8, color=MUTED,
             after=0, spacing=0.9)
        return
    card(slide, x, y, w, 0.92, accent=accent)
    text(slide, x + 0.20, y + 0.13, w - 0.3, 0.42, value, size=20, color=INK, bold=True,
         after=0, spacing=0.9)
    text(slide, x + 0.20, y + 0.56, w - 0.3, 0.25, label, size=9.5, color=MUTED,
         after=0, spacing=0.9)


# ===========================================================================
# 01 封面
# ===========================================================================
s = new_slide(DARK_BG)
rect(s, 7.15, 0, 6.2, 7.5, fill=DARK_BG2)
rect(s, 7.15, 0, 0.055, 7.5, fill=BLUE)
# 装饰
rect(s, 11.2, -0.9, 3.2, 3.2, fill="1B324B", radius=0.5)
rect(s, 12.2, 5.6, 2.6, 2.6, fill="1B324B", radius=0.5)

text(s, 0.9, 1.20, 6.0, 0.3, "项目报告 · PROJECT REPORT", size=11, color="7FB2E5", bold=True,
     after=0, spacing=0.9)
text(s, 0.9, 1.62, 6.4, 1.9, ["Assistant", "文件管理助手"], size=42, color=WHITE, bold=True,
     after=0, spacing=1.0)
rect(s, 0.92, 3.55, 0.9, 0.07, fill="E8A33D")
text(s, 0.9, 3.82, 6.2, 0.5, "Windows 桌面搜索与文件治理 · v0.4.1", size=18, color="C9D6E5",
     after=0, spacing=1.0)
text(s, 0.9, 4.42, 5.9, 0.8,
     ["Alt+Space 搜应用与文件，顺手把下载接住、归类、追踪去向。"],
     size=13, color="A9BBCD", after=0, spacing=1.3)

chips = ["C++20", "Qt 6 Quick", "SQLite", "214 commits", "27 篇 devlog"]
cx = 0.9
for c in chips:
    cw = cwidth(c, 10) + 0.12
    rect(s, cx, 5.42, cw, 0.36, fill=None, line="3E5873", radius=0.5)
    text(s, cx, 5.42, cw, 0.36, c, size=10, color="C9D6E5", align=PP_ALIGN.CENTER,
         anchor=MSO_ANCHOR.MIDDLE, after=0, spacing=0.9)
    cx += cw + 0.14

rect(s, 0.9, 6.55, 5.6, 0.01, fill="2C4863")
text(s, 0.9, 6.68, 5.8, 0.3, [[{"runs": [("GitHub  ", {"color": "7FB2E5"}), ("ice-tea-w/Assistant", {"color": "C9D6E5"})]}]],
     size=11, after=0, spacing=0.9)
text(s, 0.9, 6.68, 5.6, 0.3, "2026 年 12 月", size=11, color="A9BBCD", align=PP_ALIGN.RIGHT,
     after=0, spacing=0.9)

picture(s, "insight.png", 7.75, 1.55, 4.95)
text(s, 7.75, 5.25, 4.95, 0.3, "主面板 · 数据看板（当前构建）", size=10, color="8FA6BD",
     after=0, spacing=0.9)
text(s, 7.75, 5.75, 4.9, 0.8,
     ["搜索只是入口，", "重头戏在文件治理。"], size=17, color=WHITE, bold=True, after=0, spacing=1.15)

# ===========================================================================
# 02 报告导览
# ===========================================================================
s = new_slide()
header(s, "CONTENTS · 报告导览", "五个章节，从定位到落地")
items = [
    ("01", "项目概览", "定位、痛点与解法", "它是什么，解决什么问题"),
    ("02", "架构与实现", "四层结构、技术栈、工程结构", "每一层边界都写在明面上"),
    ("03", "重点能力", "检索 / 索引 / 收件箱 / 同步 / 安全 / 插件", "六条主线的设计与取舍"),
    ("04", "工程质量", "测试、文档、打包与可复现", "让「可信」可以被检查"),
    ("05", "现状与展望", "真实性能数据、已知限制、路线图", "不粉饰，也不止步"),
]
x = 0.62
for i, (num, title, sub, desc) in enumerate(items):
    card(s, x, 1.85, 2.30, 2.75, accent=BLUE if i % 2 == 0 else NAVY)
    text(s, x + 0.22, 2.05, 1.8, 0.55, num, size=30, color="C5D3E2", bold=True, after=0, spacing=0.9)
    text(s, x + 0.22, 2.75, 1.95, 0.36, title, size=14.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 0.22, 3.16, 1.95, 0.9, sub, size=10.5, color=MUTED, after=0, spacing=1.15)
    text(s, x + 0.22, 4.02, 1.95, 0.5, desc, size=9.5, color=BLUE, after=0, spacing=1.1)
    x += 2.44

rect(s, 0.62, 5.15, 12.1, 0.012, fill=LINE)
text(s, 0.62, 5.36, 12.1, 0.32, "阅读提示", size=11, color=INK, bold=True, after=0, spacing=0.9)
text(s, 0.62, 5.72, 12.1, 0.9, [
    "· 数据与结论来自仓库 README、docs/architecture 与 docs/devlog，以及本机当前构建（v0.4.1，2026-12-23）。",
    "· 性能数字为开发机 Release 实测（NVMe SSD），可用仓库里的 assistant_bench 复现；未达标的指标会直接标注。",
    "· 界面截图全部来自当前构建的真实窗口，不是设计稿。",
], size=11, color=MUTED, after=0, spacing=1.25)

# ===========================================================================
# 03 项目是什么
# ===========================================================================
s = new_slide()
header(s, "01 · 项目概览", "搜索只是入口，重头戏在文件治理")
text(s, 0.62, 1.62, 6.1, 1.35, [
    "一个用 C++20 + Qt 6 Quick 写的 Windows 桌面工具。",
    "Alt+Space 唤起统一检索，同时接管下载文件、追踪去向、同步多台机器，",
    "并提供可安装的插件市场。",
], size=12.5, color=INK, after=2, spacing=1.35)

rows = [
    ("不是启动器换皮", "搜索只是入口；文件索引、下载收件箱、同步、插件都是独立模块，有设计文档与测试。"),
    ("不是网盘同步", "6 位码直连、不中继，凭据留在本机；CGNAT 环境明确不支持，不假装能打洞。"),
    ("不是安全沙箱", "插件进程内完全信任，只做路径与权限门控——真要隔离得换进程/权限模型。"),
]
y = 3.12
for t_, d_ in rows:
    rect(s, 0.62, y + 0.06, 0.055, 0.62, fill=AMBER)
    text(s, 0.82, y, 5.9, 0.28, t_, size=11.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 0.82, y + 0.30, 5.85, 0.5, d_, size=10.5, color=MUTED, after=0, spacing=1.15)
    y += 0.92

kw = [
    ("检索", "应用 / 文件 / 计算器 / 插件结果统一排序", "Alt+Space"),
    ("索引", "Win32 扫描 + 事件增量，20 万级可交互", "快照 COW"),
    ("收件箱", "识别下载完成 → 查重 → 归档 → 追踪去向", "FileId / quickSig"),
    ("同步", "两台机器 6 位码直连，双向差集", "TLS + HMAC"),
    ("插件", "扩展点 / 服务注入 / 可回收生命周期", "API v2"),
]
x = 7.05
for i, (t_, d_, tag) in enumerate(kw):
    card(s, x, 1.62 + i * 0.88, 5.65, 0.78, accent=BLUE if i % 2 == 0 else NAVY)
    text(s, x + 0.22, 1.69 + i * 0.88, 0.9, 0.3, t_, size=12.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 1.12, 1.70 + i * 0.88, 3.5, 0.28, d_, size=10.5, color=MUTED, after=0, spacing=0.9)
    text(s, x + 1.12, 2.00 + i * 0.88, 4.3, 0.26, tag, size=9.5, color=BLUE, after=0, spacing=0.9)

text(s, 0.62, 6.02, 12.1, 0.3, "规模与投入", size=11, color=INK, bold=True, after=0, spacing=0.9)
stat(s, 0.62, 6.32, 2.85, "214", "git 提交（2026-07-21 起）", compact=True)
stat(s, 3.62, 6.32, 2.85, "4.5 万行", "211 个源文件（src/include/qml/tests）", compact=True)
stat(s, 6.62, 6.32, 2.85, "73 篇", "Markdown 文档（含 27 篇 devlog）", compact=True)
stat(s, 9.62, 6.32, 2.85, "17 个", "ctest 测试目标", compact=True)
footer(s, 3)

# ===========================================================================
# 04 痛点 → 解法
# ===========================================================================
s = new_slide()
header(s, "01 · 项目概览", "四个真实痛点，对应四套做法")
pairs = [
    ("找文件", "翻目录、记路径、等索引；搜到了还要切窗口打开",
     "Alt+Space 统一检索", "应用 / 文件 / 计算器 / 插件结果一次排序；支持 :doc、ext:、in:、size:、date:、-否定 与完整短语。"),
    ("下载越堆越乱", "文件移走后不知道去哪，重复文件不敢删",
     "收件箱 + 去向追踪", "完成判定 → 接管 → 查重裁决 → 规则归档 → journal 可撤销；同卷/跨卷/多级移动仍能追踪。"),
    ("多设备同步受限", "依赖网盘或中继，速度、隐私都不在自己手里",
     "6 位码直连", "TLS 1.2+（Schannel）+ 挑战应答 HMAC，三方差集，冲突生成副本；凭据本地存储。"),
    ("扩展只能改核心", "新能力进不来，生态长不出来",
     "插件市场 + API v2", "扩展点、服务注入、可回收生命周期；安装/校验/启停/卸载全流水线，内置 6 款插件。"),
]
y = 1.62
for i, (pain, painDesc, sol, solDesc) in enumerate(pairs):
    card(s, 0.62, y, 4.15, 1.12, accent=RED)
    text(s, 0.84, y + 0.14, 3.7, 0.3, pain, size=12, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 0.84, y + 0.46, 3.72, 0.58, painDesc, size=10, color=MUTED, after=0, spacing=1.1)
    text(s, 4.86, y + 0.38, 0.4, 0.4, "→", size=20, color=BLUE, bold=True, align=PP_ALIGN.CENTER, after=0)
    card(s, 5.36, y, 7.36, 1.12, accent=GREEN)
    text(s, 5.58, y + 0.14, 6.9, 0.3, sol, size=12, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 5.58, y + 0.46, 6.95, 0.58, solDesc, size=10.2, color=MUTED, after=0, spacing=1.12)
    y += 1.24
footer(s, 4)

# ===========================================================================
# 05 架构
# ===========================================================================
s = new_slide()
header(s, "02 · 架构与实现", "四层架构，边界写在明面上")
bands = [
    ("界面层", "QML：搜索浮窗 · 主面板 · 插件页", BLUE, "UI"),
    ("桥接层", "AppBridge · PanelBridge · SyncBridge · InboxBridge · PluginBridge", NAVY, "BRIDGE"),
    ("能力域", "检索 · 文件索引 · 下载收件箱 · 设备同步 · 插件系统 · 安全", BLUE, "DOMAIN"),
    ("基础设施", "SQLite（每域独立库 + 迁移）· Logger · ConfigManager · Win32", NAVY, "INFRA"),
]
for i, (name, desc, col, en) in enumerate(bands):
    y = 1.60 + i * 1.18
    card(s, 0.62, y, 7.55, 0.94, accent=col)
    text(s, 0.86, y + 0.16, 1.15, 0.32, name, size=14, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 0.86, y + 0.52, 1.15, 0.25, en, size=8.5, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 2.02, y + 0.20, 5.95, 0.55, desc, size=11.2, color=INK, after=0, spacing=1.1)
    if i < 3:
        text(s, 4.25, y + 0.88, 0.3, 0.3, "▼", size=9, color="9FB3C8", align=PP_ALIGN.CENTER, after=0)

text(s, 8.55, 1.58, 4.15, 0.32, "三条刻意的边界（不是漏做）", size=12, color=INK, bold=True,
     after=0, spacing=0.9)
boundaries = [
    ("索引不走 USN/MFT", "需要管理员权限且只支持 NTFS；这里用 ReadDirectoryChangesW + 冷启动快照，换零权限与通用性。"),
    ("同步不做中继", "直连优先；CGNAT / 对称 NAT 明确不支持，而不是假装能打洞。"),
    ("插件不是安全沙箱", "进程内完全信任，只做路径与权限门控；真要隔离得换进程/权限模型。"),
]
y = 2.00
for t_, d_ in boundaries:
    card(s, 8.55, y, 4.17, 1.30, accent=AMBER)
    text(s, 8.78, y + 0.14, 3.8, 0.3, t_, size=11.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 8.78, y + 0.48, 3.82, 0.78, d_, size=9.8, color=MUTED, after=0, spacing=1.14)
    y += 1.44
text(s, 0.62, 6.42, 12.1, 0.3,
     "依赖方向：界面 → 桥接 → 能力域 → 基础设施（单向）。每个能力域只认识自己的桥与自己的库。",
     size=10.5, color=MUTED, after=0, spacing=0.9)
footer(s, 5)

# ===========================================================================
# 06 技术栈与工程结构
# ===========================================================================
s = new_slide()
header(s, "02 · 架构与实现", "技术选型与工程结构")
text(s, 0.62, 1.58, 5.6, 0.3, "技术栈", size=12, color=INK, bold=True, after=0, spacing=0.9)
stack = [
    ("语言", "C++20（MSVC，/utf-8）"),
    ("GUI", "Qt 6 Quick / QML + QuickControls2"),
    ("构建", "CMake 3.20+ · Visual Studio 2022"),
    ("依赖", "vcpkg（x64-windows）：Qt6、spdlog、nlohmann_json、miniz"),
    ("存储", "SQLite（WAL）；每域独立库 + 独立连接 + 前向迁移"),
    ("测试", "Qt Test：17 个 ctest 目标 + golden + benchmark"),
    ("打包", "Inno Setup 6：per-user 安装，固定 AppId 覆盖升级"),
]
y = 1.96
for k, v in stack:
    rect(s, 0.62, y, 5.56, 0.008, fill=LINE)
    text(s, 0.62, y + 0.12, 0.9, 0.28, k, size=10.5, color=BLUE, bold=True, after=0, spacing=0.9)
    text(s, 1.48, y + 0.12, 4.7, 0.44, v, size=10.5, color=INK, after=0, spacing=1.1)
    y += 0.58
rect(s, 0.62, y, 5.56, 0.008, fill=LINE)

text(s, 6.55, 1.58, 6.1, 0.3, "工程结构", size=12, color=INK, bold=True, after=0, spacing=0.9)
rect(s, 6.55, 1.94, 6.17, 3.42, fill="0F1E30", radius=0.05)
tree = [
    "Assistant/",
    "├─ include/        core · database · ui · contract",
    "├─ src/            按能力域分目录（plugin / sync / inbox / pptx …）",
    "├─ resources/qml/  页面与 Style.qml 单例",
    "├─ tests/          QTest · golden · benchmark",
    "├─ docs/",
    "│   ├─ architecture/  检索 / 治理 / 同步 / 插件 / 四模块",
    "│   ├─ devlog/        27 篇开发日志与故障复盘",
    "│   ├─ troubleshooting/ 踩坑记录（junction、UNC、moc…）",
    "│   └─ reports/       本报告与插件文档",
    "├─ tools/          file_guard_cpp · 插件打包 / 市场脚本",
    "└─ installer/      Inno Setup 脚本",
]
text(s, 6.78, 2.10, 5.8, 3.2, tree, size=9.3, color="C9D6E5", font=MONO, after=0, spacing=1.22)

stat(s, 6.55, 5.52, 1.92, "214", "提交（7 月起）")
stat(s, 8.62, 5.52, 1.92, "211", "源文件")
stat(s, 10.69, 5.52, 2.03, "4.5万", "行代码")
footer(s, 6)

# ===========================================================================
# 07 全局检索
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "全局检索：一次输入，多源合并")
flow = [("Alt+Space", "唤起搜索浮窗"), ("QueryParser", "自由词 AND / -否定 / 短语"), ("Providers", "内置 · 计算器 · 文件 · 插件"),
        ("k-way merge", "score ↓，priority 兜底"), ("结果列表", "↑↓ 选择 · Enter 打开")]
x = 0.62
for i, (t_, d_) in enumerate(flow):
    card(s, x, 1.62, 2.10, 1.02, accent=BLUE if i % 2 == 0 else NAVY)
    text(s, x + 0.20, 1.74, 1.8, 0.32, t_, size=12, color=INK, bold=True, after=0, spacing=0.9)
    text(s, x + 0.20, 2.08, 1.82, 0.42, d_, size=9, color=MUTED, after=0, spacing=1.08)
    if i < 4:
        text(s, x + 2.10, 1.95, 0.3, 0.3, "›", size=16, color="9FB3C8", bold=True, align=PP_ALIGN.CENTER, after=0)
    x += 2.38

text(s, 0.62, 2.98, 5.0, 0.3, "查询语法（直接敲，不用记命令）", size=11.5, color=INK, bold=True, after=0, spacing=0.9)
chips = [":doc", ":img", "ext:pdf", "in:downloads", "size:>10mb", "date:7d", "-草稿", "\"完整短语\""]
cx, cy = 0.62, 3.38
for c in chips:
    w = chip(s, cx, cy, c, size=10, fill="EEF4FB", line="D5E3F2", color=NAVY)
    cx += w + 0.12
    if cx > 6.0:
        cx, cy = 0.62, cy + 0.44

points = [
    ("过滤先于打分", "带过滤 token 时先缩小集合，再打分；只带过滤 token 时按 mtime 列最近文件。"),
    ("每个 provider 自截", "单个来源最多 top-20，合并上限 50——来源多了也不会把搜索拖慢。"),
    ("插件可扩展", "插件通过 search.providers 注册 query(text, limit)，结果带 type / path，url 与 file 可回车打开。"),
]
y = 4.52
for t_, d_ in points:
    card(s, 0.62, y, 12.1, 0.72, accent=BLUE)
    text(s, 0.86, y + 0.12, 2.5, 0.3, t_, size=11, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 3.35, y + 0.12, 9.1, 0.5, d_, size=10.2, color=MUTED, after=0, spacing=1.05)
    y += 0.82
footer(s, 7)

# ===========================================================================
# 08 文件索引 + 性能
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "文件索引：把 20 万级文件做成交互体验")
text(s, 0.62, 1.58, 6.4, 0.3, "索引与查询链路", size=12, color=INK, bold=True, after=0, spacing=0.9)
steps = [
    ("采集", "Win32 句柄栈 DFS（FindFirstFileExW）；不跟随 junction、目录级剪枝；工程哨兵前瞻"),
    ("快照", "不可变只读快照 + COW 发布；查询零锁，读侧拿一份即用"),
    ("查询", "QueryEngine：过滤 → 打分（tier / 子序列 / 有界编辑距离）→ top-K 最小堆"),
    ("增量", "ReadDirectoryChangesW + OVERLAPPED；60 ms 合并；溢出 / 大批量转全量重扫"),
    ("冷启动", "先载 SQLite 快照立即可查，再后台校正；目录 mtime 闸门（24h、tick 精度）"),
]
y = 1.96
for i, (t_, d_) in enumerate(steps):
    card(s, 0.62, y, 6.55, 0.80, accent=BLUE if i % 2 == 0 else NAVY)
    text(s, 0.88, y + 0.09, 1.0, 0.3, t_, size=11, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 1.75, y + 0.09, 5.25, 0.62, d_, size=9.6, color=MUTED, after=0, spacing=1.05)
    y += 0.90

text(s, 7.55, 1.58, 5.1, 0.3, "实测数字（Release · NVMe SSD）", size=12, color=INK, bold=True, after=0, spacing=0.9)
metrics = [
    ("31,845", "文件全量扫描 459–502 ms（约 6.7 万文件/s）"),
    ("265 ms", "冷启动可查询（32,953 条索引）"),
    ("77–81 ms", "20 万条索引 · 1–3 字符查询 P50"),
    ("0 次", "24h 内二次启动的目录枚举次数"),
]
for i, (v, l) in enumerate(metrics):
    yy = 1.96 + i * 0.98
    card(s, 7.55, yy, 5.17, 0.86, accent=GREEN if i == 0 else BLUE)
    text(s, 7.80, yy + 0.10, 1.9, 0.4, v, size=17, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 9.70, yy + 0.14, 2.92, 0.58, l, size=9.3, color=MUTED, after=0, spacing=1.05)

card(s, 7.55, 6.02, 5.17, 0.78, fill="FFF7E8", line="F0D9AE", accent=AMBER)
text(s, 7.80, 6.14, 4.8, 0.56,
     "未完的目标：20 万条 3 ms。需要位图预筛 + 目录字典编码；方案已写，尚未实现。",
     size=9.6, color="7A5518", after=0, spacing=1.05)
footer(s, 8)

# ===========================================================================
# 09 下载收件箱与追踪
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "下载收件箱与去向追踪")
steps2 = [
    ("完成判定", "临时后缀 / 稳定期 / 独占打开退避；识别「下载真的结束」"),
    ("接管", "MoveFileExW 移入收件箱；登记 FileId 与 quickSig"),
    ("查重与规则", "quickSig 查重 → dup_of；规则按 kind / size 匹配，suggest / move / skip"),
    ("对账", "journal（intent / done）+ 启动双对账；自动归档可撤销"),
    ("追踪", "同卷 FileId / 跨卷 size+mtime+quickSig / 多级移动链 / 离线反查"),
]
y = 1.60
for i, (t_, d_) in enumerate(steps2):
    card(s, 0.62, y, 6.05, 0.74, accent=BLUE if i % 2 == 0 else NAVY)
    text(s, 0.86, y + 0.09, 1.25, 0.3, t_, size=10.8, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 2.02, y + 0.09, 4.5, 0.58, d_, size=9.4, color=MUTED, after=0, spacing=1.05)
    y += 0.84

rect(s, 0.62, 5.85, 6.05, 0.01, fill=LINE)
text(s, 0.62, 5.96, 6.05, 0.82, [
    [{"runs": [("安全出口：", {"bold": True, "color": INK}),
               ("删除只走回收站（SHFileOperationW + FOF_ALLOWUNDO），永不 DeleteFile；", {"color": MUTED})]}],
    [{"runs": [("界面没有「删除」按钮，只有「撤销自动归档」与查重裁决。", {"color": MUTED})]}],
], size=9.6, after=0, spacing=1.15)

picture(s, "downloads.png", 6.95, 1.60, 5.75, "最近下载：待整理 / 已移出 / 全部；本机暂无下载，截图为空状态")

footer(s, 9)

# ===========================================================================
# 10 设备同步
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "设备同步：6 位码直连，不走网盘")
flow2 = [
    ("配对", "6 位码 + 短窗 SAS；生成 RSA-2048 自签身份"),
    ("通道", "TLS 1.2+（Schannel）· 单向按指纹固定 host · 挑战应答 HMAC"),
    ("协议", "ASYN v2 帧：List 分页 / Get / Put / Delete"),
    ("同步", "三方差集（本地 / 上次基线 / 对端清单）→ 动作；冲突生成副本"),
    ("保护", "PathGuard（穿越 / 保留名 / junction 复核）；按 IP 5 次失败锁 60 s"),
]
y = 1.60
for i, (t_, d_) in enumerate(flow2):
    card(s, 0.62, y, 6.05, 0.74, accent=GREEN if i == 3 else BLUE)
    text(s, 0.86, y + 0.09, 1.15, 0.3, t_, size=10.8, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 1.92, y + 0.09, 4.6, 0.58, d_, size=9.4, color=MUTED, after=0, spacing=1.05)
    y += 0.84

rect(s, 0.62, 5.95, 6.05, 0.01, fill=LINE)
text(s, 0.62, 6.06, 6.05, 0.8, [
    [{"runs": [("能力：", {"bold": True, "color": INK}),
               ("双向主动同步；单文件直发 + 离线队列（退避重试）；凭据落 devices 表。", {"color": MUTED})]}],
    [{"runs": [("取舍：", {"bold": True, "color": INK}),
               ("不做中继；CGNAT / 对称 NAT 环境连不上——写在限制里，而不是藏起来。", {"color": MUTED})]}],
], size=9.6, after=0, spacing=1.15)

picture(s, "sync.png", 6.95, 1.60, 5.75, "设备同步：6 位码配对、监听状态、设备列表（当前构建）")
footer(s, 10)

# ===========================================================================
# 11 安全中心
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "安全中心：独立进程，缺失就降级")
picture(s, "security.png", 0.62, 1.62, 5.6, "安全中心（当前构建）")
features = [
    ("审计链", "记录文件操作与安全事件，可回溯"),
    ("备份库", "重要文件在被操作前留一份可恢复的副本"),
    ("保险箱", "首版只承诺静止态加密（提案 v2 的边界）"),
    ("敏感文件扫描", "实验性能力；扫描结果只作提示，不自动处置"),
]
y = 1.62
for i, (t_, d_) in enumerate(features):
    card(s, 6.55, y, 6.17, 0.86, accent=GREEN if i % 2 == 0 else NAVY)
    text(s, 6.80, y + 0.11, 1.8, 0.3, t_, size=11.5, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 6.80, y + 0.45, 5.6, 0.34, d_, size=9.8, color=MUTED, after=0, spacing=1.0)
    y += 0.96

card(s, 6.55, 5.62, 6.17, 1.0, fill="EEF7F1", line="CFE3D6", accent=GREEN)
text(s, 6.80, 5.74, 5.7, 0.8, [
    [{"runs": [("独立进程 ", {"bold": True, "color": INK}),
               ("file_guard.exe --json；主程序缺失模块时只读降级、不阻塞启动。", {"color": MUTED})]}],
    [{"runs": [("删除只走回收站；策略库（security.db）与文件操作网关属于下一阶段。", {"color": MUTED})]}],
], size=9.6, after=0, spacing=1.15)
footer(s, 11)

# ===========================================================================
# 12 插件系统
# ===========================================================================
s = new_slide()
header(s, "03 · 重点能力", "插件市场：可安装、可启停、可回收")
text(s, 0.62, 1.58, 6.0, 0.3, "API v2 的三个机制", size=11.5, color=INK, bold=True, after=0, spacing=0.9)
mech = [
    ("扩展点", "nav.pages / commands / search.providers；注册返回句柄，可单独撤销"),
    ("服务注入", "settings · notify · logger · open · clipboard · sound · pptx；inject 缺服务即拒绝启用"),
    ("可回收生命周期", "注册句柄 + onDispose；停用/卸载按逆序回收，单个失败不中断"),
]
y = 1.96
for t_, d_ in mech:
    card(s, 0.62, y, 6.05, 0.80, accent=BLUE)
    text(s, 0.86, y + 0.10, 1.7, 0.3, t_, size=11.2, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 2.28, y + 0.10, 4.25, 0.62, d_, size=9.0, color=MUTED, after=0, spacing=1.05)
    y += 0.90

text(s, 0.62, 4.66, 6.0, 0.3, "安装流水线", size=11.5, color=INK, bold=True, after=0, spacing=0.9)
pipe_rows = [["inspect", "download", "sha256", "extract"], ["validate", "commit", "enable"]]
py = 5.00
for row in pipe_rows:
    cx = 0.62
    for p in row:
        w = chip(s, cx, py, p, size=8.8, fill="EEF4FB", line="D5E3F2", color=NAVY)
        cx += w + 0.10
    py += 0.36
text(s, 0.62, 5.74, 6.05, 0.3, "zip-slip 防护 · 版本/接口校验 · 失败清理 · 升级保留 data/ 与启用状态",
     size=9.2, color=MUTED, after=0, spacing=0.9)

text(s, 0.62, 6.06, 6.0, 0.3, "内置 6 款插件", size=11, color=INK, bold=True, after=0, spacing=0.9)
plugins = ["文本工具", "颜色工具", "单位换算", "番茄钟", "大纲转 PPT", "答辩 PPT"]
cx = 0.62
for p in plugins:
    w = chip(s, cx, 6.40, p, size=9.5, fill="FFFFFF", line=LINE, color=INK)
    cx += w + 0.09

picture(s, "plugins.png", 6.95, 1.60, 5.75, "插件市场：已安装 / 可安装、更新、启停（当前构建）")
text(s, 6.95, 6.10, 5.75, 0.6,
     "本机已装 2 款、可安装 5 款；新版 PPT 插件由本轮的 pptx 服务生成 .pptx。",
     size=9.4, color=MUTED, after=0, spacing=1.05)
footer(s, 12)

# ===========================================================================
# 13 工程质量
# ===========================================================================
s = new_slide()
header(s, "04 · 工程质量", "工程质量：让「可信」可以被检查")
stats = [("17", "ctest 测试目标", BLUE), ("151", "QTest 用例", NAVY), ("914", "插件断言", BLUE),
         ("73", "篇 Markdown 文档", NAVY), ("27", "篇开发日志", BLUE)]
x = 0.62
for v, l, col in stats:
    stat(s, x, 1.62, 2.34, v, l, accent=col)
    x += 2.44

quality = [
    ("基准与回归", "assistant_bench 性能基准 + golden 语义对比；改动前后可复现；CI 跑全套，net_tls 已知失败已排除。"),
    ("数据层纪律", "每个域一个独立 SQLite 库 + 独立连接；PRAGMA user_version 前向迁移；派生数据可删库重扫。"),
    ("接口可诊断", "稳定错误码（invalid-manifest / checksum / missing-service …）；插件启用失败给出具体原因。"),
    ("打包可复现", "deploy 递归解析 DLL 依赖并生成 qt.conf；Inno Setup per-user 安装，固定 AppId 支持覆盖升级。"),
]
y = 2.94
for t_, d_ in quality:
    card(s, 0.62, y, 12.1, 0.78, accent=GREEN if t_ == "基准与回归" else BLUE)
    text(s, 0.88, y + 0.10, 2.3, 0.3, t_, size=11, color=INK, bold=True, after=0, spacing=0.9)
    text(s, 3.10, y + 0.10, 9.2, 0.55, d_, size=10.2, color=MUTED, after=0, spacing=1.05)
    y += 0.88

text(s, 0.62, 6.44, 12.1, 0.3,
     "复现路径：README「测试」→ ctest；插件单测：cmake -B build-tests -S tests 后运行 assistant_core_tests。",
     size=9.6, color=MUTED, after=0, spacing=0.9)
footer(s, 13)

# ===========================================================================
# 14 现状与展望
# ===========================================================================
s = new_slide()
header(s, "05 · 现状与展望", "诚实的现状，和下一步")
text(s, 0.62, 1.58, 5.8, 0.3, "已知限制（写在 README 里）", size=12, color=INK, bold=True, after=0, spacing=0.9)
limits = [
    "只支持 Windows 10/11 x64；Qt 6 + vcpkg 构建链偏重。",
    "安装包未签名；自动更新、崩溃报告（Crashpad）未接。",
    "插件在进程内运行：完全信任 + 能力门控，不是安全沙箱。",
    "设备同步不做中继；CGNAT / 对称 NAT 环境连不上。",
    "20 万条查询 P50 77–81 ms，距 3 ms 目标仍有差距。",
    "安全中心的策略库与文件操作网关，仍在下一阶段。",
]
y = 1.98
for item in limits:
    rect(s, 0.62, y + 0.13, 0.07, 0.07, fill=RED, radius=0.5)
    text(s, 0.85, y, 5.55, 0.56, item, size=10.6, color=INK, after=0, spacing=1.16)
    y += 0.62

text(s, 6.95, 1.58, 5.8, 0.3, "里程碑与路线图", size=12, color=INK, bold=True, after=0, spacing=0.9)
milestones = [
    ("2026-07", "立项：Hello 窗口与编译环境"),
    ("v0.2.0", "搜索、计算器、应用启动器、文件搜索"),
    ("v0.3.0", "主面板、待办 / 笔记 / 剪贴板、设置"),
    ("v0.4.0", "文件子系统 A/B/C：索引、治理、收件箱"),
    ("v0.4.1", "同步页重构、双向主动同步"),
    ("2026-12", "插件市场 + sound / search / pptx 能力"),
    ("下一步", "A6b 性能、A7b 收尾、A8 拼音首字母、安全策略库"),
]
y = 1.98
rect(s, 7.10, y + 0.06, 0.03, 4.40, fill=LINE)
for i, (when, what) in enumerate(milestones):
    done = i < 6
    rect(s, 7.03, y + 0.10, 0.17, 0.17, fill=BLUE if done else AMBER, radius=0.5)
    text(s, 7.36, y, 1.05, 0.26, when, size=10, color=BLUE if done else AMBER, bold=True, after=0, spacing=0.9)
    text(s, 8.38, y, 4.35, 0.44, what, size=10.2, color=INK, after=0, spacing=1.08)
    y += 0.66
footer(s, 14)

# ===========================================================================
# 15 结束
# ===========================================================================
s = new_slide(DARK_BG)
rect(s, 0, 0, 13.333, 0.10, fill=BLUE)
rect(s, 9.6, 3.7, 4.2, 4.2, fill=DARK_BG2, radius=0.5)
text(s, 0.9, 1.35, 8.0, 0.3, "THANK YOU", size=11, color="7FB2E5", bold=True, after=0, spacing=0.9)
text(s, 0.9, 1.80, 8.2, 0.9, "谢谢", size=46, color=WHITE, bold=True, after=0, spacing=0.95)
text(s, 0.9, 2.92, 8.0, 0.5, "欢迎提问与交流", size=16, color="C9D6E5", after=0, spacing=1.0)

takes = [
    ("搜索只是入口", "文件索引、收件箱、同步、插件，才是这个项目的重头戏。"),
    ("边界写在明面上", "不走 USN、不做中继、不是沙箱——取舍公开，测试可复现。"),
    ("可信来自工程", "214 次提交、17 个测试目标、73 篇文档，每一个数字都能在仓库里查到。"),
]
y = 3.72
for i, (t_, d_) in enumerate(takes):
    rect(s, 0.90, y + 0.10, 0.055, 0.62, fill="E8A33D")
    text(s, 1.08, y, 7.2, 0.32, t_, size=12.5, color=WHITE, bold=True, after=0, spacing=0.9)
    text(s, 1.08, y + 0.34, 7.0, 0.44, d_, size=10.5, color="A9BBCD", after=0, spacing=1.12)
    y += 0.92

rect(s, 0.9, 6.42, 7.4, 0.01, fill="2C4863")
text(s, 0.9, 6.58, 7.6, 0.32, [[{"runs": [("GitHub  ", {"color": "7FB2E5"}), ("ice-tea-w/Assistant", {"color": "C9D6E5"})]}]],
     size=11, after=0, spacing=0.9)
text(s, 0.9, 6.58, 7.4, 0.32, "2026 年 12 月 · v0.4.1", size=10.5, color="A9BBCD", align=PP_ALIGN.RIGHT,
     after=0, spacing=0.9)

OUT.parent.mkdir(parents=True, exist_ok=True)
prs.save(OUT)
print(f"saved {OUT} ({OUT.stat().st_size} bytes), slides={len(prs.slides)}")
