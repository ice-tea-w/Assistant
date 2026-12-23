"""生成内置的 PPTX 母版（resources/templates/assistant-blank.pptx）。

只生成一次并提交进仓库；运行时由 PptxBuilder 读这个母版，往里塞自己的
slide XML（主题、master、layout、theme 都复用这里的）。

用法（开发机）：
    python tools/make-pptx-template.py

需要 python-pptx。
"""

from pathlib import Path
import io
import zipfile

from pptx import Presentation
from pptx.util import Inches

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "resources" / "templates" / "assistant-blank.pptx"


def build_blank() -> bytes:
    prs = Presentation()
    prs.slide_width = Inches(13.333)
    prs.slide_height = Inches(7.5)
    buf = io.BytesIO()
    prs.save(buf)
    return buf.getvalue()


def normalize(data: bytes) -> bytes:
    """把 slideSize 标成 16:9；去掉模板缩略图，避免 PowerPoint 里显示空缩略图。"""
    src = zipfile.ZipFile(io.BytesIO(data))
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for item in src.infolist():
            if item.filename == "docProps/thumbnail.jpeg":
                continue
            payload = src.read(item.filename)
            if item.filename == "ppt/presentation.xml":
                text = payload.decode("utf-8")
                text = text.replace(' type="screen4x3"', ' type="screen16x9"')
                payload = text.encode("utf-8")
            elif item.filename == "_rels/.rels":
                text = payload.decode("utf-8")
                # 缩略图部分已删除 → 关系也要摘掉，否则包是坏的
                import re
                text = re.sub(
                    r'<Relationship[^>]*Target="docProps/thumbnail\.jpeg"[^>]*/>', "", text
                )
                payload = text.encode("utf-8")
            dst.writestr(item, payload)
    return out.getvalue()


def main() -> None:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(normalize(build_blank()))
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
