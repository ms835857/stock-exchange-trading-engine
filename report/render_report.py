"""Render FINAL_REPORT.md and its charts as a print-ready PDF.

Install python3-reportlab and python3-pil before running this script.
"""

from __future__ import annotations

import re
from pathlib import Path
from xml.sax.saxutils import escape

from PIL import Image as PillowImage
from reportlab.lib import colors
from reportlab.lib.enums import TA_CENTER
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle, getSampleStyleSheet
from reportlab.lib.units import mm
from reportlab.platypus import (
    Image,
    Paragraph,
    SimpleDocTemplate,
    Spacer,
    Table,
    TableStyle,
)


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "report" / "FINAL_REPORT.md"
OUTPUT = ROOT / "report" / "FINAL_REPORT.pdf"
INK = colors.HexColor("#20334b")
BLUE = colors.HexColor("#23598c")
LIGHT = colors.HexColor("#edf3f9")


def inline(markdown: str) -> str:
    text = escape(markdown)
    text = re.sub(r"`([^`]+)`", r'<font face="Courier">\1</font>', text)
    return re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", text)


def styles():
    result = getSampleStyleSheet()
    result.add(ParagraphStyle(
        name="ReportTitle", parent=result["Title"], fontName="Helvetica-Bold",
        fontSize=19, leading=23, textColor=INK, spaceAfter=9,
    ))
    result.add(ParagraphStyle(
        name="ReportSubtitle", parent=result["Normal"], fontName="Helvetica-Bold",
        fontSize=10, leading=14, alignment=TA_CENTER, textColor=BLUE,
        spaceAfter=14,
    ))
    result.add(ParagraphStyle(
        name="ReportH1", parent=result["Heading1"], fontName="Helvetica-Bold",
        fontSize=13, leading=17, textColor=BLUE, spaceBefore=15, spaceAfter=7,
        keepWithNext=True,
    ))
    result.add(ParagraphStyle(
        name="ReportH2", parent=result["Heading2"], fontName="Helvetica-Bold",
        fontSize=10.5, leading=14, textColor=INK, spaceBefore=12,
        spaceAfter=5, keepWithNext=True,
    ))
    result.add(ParagraphStyle(
        name="ReportBody", parent=result["Normal"], fontName="Helvetica",
        fontSize=9.2, leading=13.8, textColor=INK, spaceAfter=8,
    ))
    result.add(ParagraphStyle(
        name="ReportCell", parent=result["Normal"], fontName="Helvetica",
        fontSize=7.8, leading=10.4, textColor=INK,
    ))
    result.add(ParagraphStyle(
        name="ReportCellHead", parent=result["ReportCell"],
        fontName="Helvetica-Bold", textColor=colors.white,
    ))
    result.add(ParagraphStyle(
        name="ReportCode", parent=result["Normal"], fontName="Courier",
        fontSize=7.7, leading=11, textColor=INK, leftIndent=8,
        rightIndent=8, spaceAfter=3, splitLongWords=True,
    ))
    return result


def table_flowable(lines: list[str], style):
    rows = [[cell.strip() for cell in line.strip().strip("|").split("|")]
            for line in lines]
    if len(rows) < 3 or len(rows[0]) != len(rows[2]):
        raise ValueError("Malformed Markdown table")
    count = len(rows[0])
    widths = [170 * mm / count] * count
    if count == 2:
        widths = [48 * mm, 122 * mm]
    data = []
    for number, row in enumerate([rows[0], *rows[2:]]):
        cell_style = style["ReportCellHead" if number == 0 else "ReportCell"]
        data.append([Paragraph(inline(value), cell_style) for value in row])
    result = Table(data, colWidths=widths, repeatRows=1, hAlign="LEFT")
    result.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, 0), BLUE),
        ("ROWBACKGROUNDS", (0, 1), (-1, -1), [colors.white, LIGHT]),
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LEFTPADDING", (0, 0), (-1, -1), 6),
        ("RIGHTPADDING", (0, 0), (-1, -1), 6),
        ("TOPPADDING", (0, 0), (-1, -1), 5),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 5),
        ("LINEBELOW", (0, -1), (-1, -1), 0.4, colors.HexColor("#c5d2df")),
    ]))
    return result


def figure(path: Path):
    if not path.is_file():
        raise FileNotFoundError(path)
    with PillowImage.open(path) as picture:
        width, height = picture.size
    scale = min(1.0, 450 / width, 210 / height)
    return Image(str(path), width=width * scale, height=height * scale,
                 hAlign="CENTER")


def footer(canvas, document):
    canvas.saveState()
    canvas.setStrokeColor(colors.HexColor("#ccd7e3"))
    canvas.line(20 * mm, 17 * mm, A4[0] - 20 * mm, 17 * mm)
    canvas.setFont("Helvetica", 8)
    canvas.setFillColor(colors.HexColor("#63758a"))
    canvas.drawString(20 * mm, 12 * mm, "Group B17 | Stock Exchange Trading Engine")
    canvas.drawRightString(A4[0] - 20 * mm, 12 * mm, str(document.page))
    canvas.restoreState()


def main():
    style = styles()
    lines = SOURCE.read_text(encoding="utf-8").splitlines()
    story = []
    index = 0
    while index < len(lines):
        line = lines[index].strip()
        if not line:
            index += 1
            continue
        if line.startswith("``` ") or line == "```" or line.startswith("```bash"):
            index += 1
            code = []
            while index < len(lines) and not lines[index].startswith("```"):
                code.append(Paragraph(escape(lines[index]), style["ReportCode"]))
                index += 1
            story.extend(code)
            story.append(Spacer(1, 6))
            index += 1
            continue
        if line.startswith("| "):
            table_lines = []
            while index < len(lines) and lines[index].startswith("|"):
                table_lines.append(lines[index])
                index += 1
            story.append(table_flowable(table_lines, style))
            story.append(Spacer(1, 8))
            continue
        if line.startswith("# "):
            story.append(Paragraph(inline(line[2:]), style["ReportTitle"]))
            index += 1
            continue
        if line.startswith("## "):
            name = "ReportSubtitle" if line.startswith("## Group ") else "ReportH1"
            story.append(Paragraph(inline(line[3:]), style[name]))
            index += 1
            continue
        if line.startswith("### "):
            story.append(Paragraph(inline(line[4:]), style["ReportH2"]))
            index += 1
            continue
        paragraph = []
        while index < len(lines) and lines[index].strip() and not lines[index].startswith(("#", "|", "```")):
            paragraph.append(lines[index].strip())
            index += 1
        content = " ".join(paragraph)
        story.append(Paragraph(inline(content), style["ReportBody"]))
        match = re.search(r"graphs/([a-z_]+\.png)", content)
        if match:
            story.append(figure(ROOT / "graphs" / match.group(1)))
            story.append(Spacer(1, 9))

    document = SimpleDocTemplate(
        str(OUTPUT), pagesize=A4, rightMargin=20 * mm, leftMargin=20 * mm,
        topMargin=18 * mm, bottomMargin=23 * mm, title="Stock Exchange Trading Engine - Final Report",
        author="Group B17", subject="Operating systems semester project",
    )
    document.build(story, onFirstPage=footer, onLaterPages=footer)
    print(OUTPUT)


if __name__ == "__main__":
    main()
