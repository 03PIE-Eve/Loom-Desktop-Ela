from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re

from fontTools import subset
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables._c_m_a_p import CmapSubtable


REPOSITORY = Path(__file__).resolve().parents[1]
WIDGET_TOOLS = REPOSITORY / "third_party/ela/ElaWidgetTools"
FONT_SHA256 = "af19d135d3a935b3ebfbd80320716ffe1202052c5f68dc2c5f1abc57005ac605"
ICONS_SHA256 = "a3a705d0e03c4fbdf1a61aece3d8fd462024b33794187ef7ee2a0764439170eb"
# Ela calls these concepts by names that have no Free Solid glyph.
FALLBACKS = {
    "ArrowDownToLine": "arrow-down-long",
    "ArrowLeftToLine": "arrow-left-long",
    "ArrowRightToLine": "arrow-right-long",
    "ArrowUpToLine": "arrow-up-long",
    "CalendarRange": "calendar-days",
    "KnifeKitchen": "utensils",
    "ListTree": "sitemap",
    "MoonStars": "moon",
    "SunBright": "sun",
}


# First-party outlines on a 24-unit grid. Inner contours use the opposite winding
# so the same glyph works with Ela's existing theme colors and state handling.
BELL_OUTLINE = (
    "M5 10Q5 4 11 3V1.5H13V3Q19 4 19 10V14L22 17V19H2V17L5 14Z "
    "M7 10V14.8L4.9 17H19.1L17 14.8V10Q17 5 12 5Q7 5 7 10Z "
    "M9 20.5H11Q11 21.5 12 21.5Q13 21.5 13 20.5H15Q15 23.4 12 23.4Q9 23.4 9 20.5Z "
)
OUTLINE_ICONS = {
    "Dash": "M2 11H22V13H2Z",
    "Square": "M2 2H22V22H2Z M4 4V20H20V4Z",
    "WindowRestore": (
        "M8 2H22V17H19V15H20V4H10V6H8Z "
        "M2 8H17V22H2Z M4 10V12H15V10Z M4 14V20H15V14Z"
    ),
    "Xmark": (
        "M5.3 4L12 10.7L18.7 4L20 5.3L13.3 12L20 18.7L18.7 20"
        "L12 13.3L5.3 20L4 18.7L10.7 12L4 5.3Z"
    ),
    "Sidebar": (
        "M1.5 3H22.5V21H1.5Z M3.5 5V19H8.5V5Z M10.5 5V19H20.5V5Z "
        "M4.5 7H7.5V8.5H4.5Z M4.5 10.5H7.5V12H4.5Z"
    ),
    "RectangleList": (
        "M1 3H23V21H1Z M3 5V19H21V5Z "
        "M5 7H7V9H5Z M9 7H19V9H9Z "
        "M5 11H7V13H5Z M9 11H19V13H9Z "
        "M5 15H7V17H5Z M9 15H19V17H9Z"
    ),
    "ArrowLeft": "M11 3.5L12.4 4.9L6.3 11H22V13H6.3L12.4 19.1L11 20.5L2.5 12Z",
    "ArrowRight": "M13 3.5L21.5 12L13 20.5L11.6 19.1L17.7 13H2V11H17.7L11.6 4.9Z",
    "MagnifyingGlass": (
        "M10 1.5A8.5 8.5 0 1 1 10 18.5A8.5 8.5 0 1 1 10 1.5Z "
        "M10 3.5A6.5 6.5 0 1 0 10 16.5A6.5 6.5 0 1 0 10 3.5Z "
        "M15.4 16.8L16.8 15.4L23 21.6L21.6 23Z"
    ),
    "GearComplex": (
        "M10 1H14L14.6 4L16 4.6L18.6 3L21 5.4L19.4 8L20 9.4L23 10V14"
        "L20 14.6L19.4 16L21 18.6L18.6 21L16 19.4L14.6 20L14 23H10"
        "L9.4 20L8 19.4L5.4 21L3 18.6L4.6 16L4 14.6L1 14V10L4 9.4"
        "L4.6 8L3 5.4L5.4 3L8 4.6L9.4 4Z "
        "M11.6 3L11 5.5L7.9 6.8L5.7 5.5L5.5 5.7L6.8 7.9L5.5 11L3 11.6"
        "V12.4L5.5 13L6.8 16.1L5.5 18.3L5.7 18.5L7.9 17.2L11 18.5L11.6 21"
        "H12.4L13 18.5L16.1 17.2L18.3 18.5L18.5 18.3L17.2 16.1L18.5 13L21 12.4"
        "V11.6L18.5 11L17.2 7.9L18.5 5.7L18.3 5.5L16.1 6.8L13 5.5L12.4 3Z "
        "M12 7.9A4.1 4.1 0 1 1 12 16.1A4.1 4.1 0 1 1 12 7.9Z "
        "M12 9.7A2.3 2.3 0 1 0 12 14.3A2.3 2.3 0 1 0 12 9.7Z"
    ),
    "Bell": BELL_OUTLINE,
    "BellExclamation": BELL_OUTLINE + "M11 7H13V12H11Z M11 13.5H13V15.5H11Z",
    "BellSlash": BELL_OUTLINE + "M1.5 3L3 1.5L22.5 21L21 22.5Z",
    "House": (
        "M12 2L23 11.5L21.7 13L20 11.5V22H4V11.5L2.3 13L1 11.5Z "
        "M12 4.7L6 9.9V20H9V14H15V20H18V9.9Z M11 16V20H13V16Z"
    ),
    "CircleUser": (
        "M12 1A11 11 0 1 1 12 23A11 11 0 1 1 12 1Z "
        "M12 3A9 9 0 1 0 12 21A9 9 0 1 0 12 3Z "
        "M12 5.5A4 4 0 1 1 12 13.5A4 4 0 1 1 12 5.5Z "
        "M12 7.4A2.1 2.1 0 1 0 12 11.6A2.1 2.1 0 1 0 12 7.4Z "
        "M6 19V17Q6 14.5 9 14.5H15Q18 14.5 18 17V19H16V17Q16 16.3 15 16.3"
        "H9Q8 16.3 8 17V19Z"
    ),
    "Copy": (
        "M8 1.5H17L22 6.5V17H8Z M10 3.5V15H20V7.3L16.2 3.5Z "
        "M2.5 7H6V9H4.5V20.5H15V19H17V22.5H2.5Z"
    ),
    "TrashCan": (
        "M3 5H8L9 2H15L16 5H21V7H20L18.5 22H5.5L4 7H3Z "
        "M10 4L9.7 5H14.3L14 4Z M6.1 7L7.3 20H16.7L17.9 7Z "
        "M9 9H11V18H9Z M13 9H15V18H13Z"
    ),
    "Filter": "M2 3H22V6L15 14V20L9 23V14L2 6Z M4 5V5.3L11 13.3V19.8L13 18.8V13.3L20 5.3V5Z",
    "ArrowDown": "M11 2H13V17.7L19.1 11.6L20.5 13L12 21.5L3.5 13L4.9 11.6L11 17.7Z",
}


def add_outlines(font):
    units = font["head"].unitsPerEm
    metrics = font["hhea"]
    center = (metrics.ascent + metrics.descent) / 2
    scale = units / 24
    transform = (scale, 0, 0, -scale, 0, center + units / 2)
    glyphs = font["glyf"]
    names = {}
    for name, outline in OUTLINE_ICONS.items():
        glyph_name = "workbench." + name
        pen = TTGlyphPen(glyphs)
        parse_path(outline, TransformPen(Cu2QuPen(pen, max_err=1), transform))
        glyph = pen.glyph()
        glyphs[glyph_name] = glyph
        glyph.recalcBounds(glyphs)
        font["hmtx"].metrics[glyph_name] = (units, glyph.xMin)
        names[name] = glyph_name
    return names


def checked_file(path, expected_sha256):
    data = path.read_bytes()
    if sha256(data).hexdigest() != expected_sha256:
        raise ValueError(f"Unexpected SHA-256 for {path}")
    return data


def active_symbols():
    references = set()
    for path in REPOSITORY.rglob("*"):
        if path.suffix not in (".cpp", ".h", ".hpp"):
            continue
        if path.relative_to(REPOSITORY).parts[0] in (".git", "build", "tests"):
            continue
        references.update(re.findall(
            r"\bElaIconType::(?:IconName::)?(\w+)\b", path.read_text(encoding="utf-8-sig")
        ))
    return references


def rebuild(font_path, metadata_path):
    checked_file(font_path, FONT_SHA256)
    metadata = json.loads(checked_file(metadata_path, ICONS_SHA256))
    font = TTFont(font_path, recalcTimestamp=False)
    original_cmap = font.getBestCmap()
    free_glyphs = {}
    for name, icon in metadata.items():
        if "solid" not in icon["free"]:
            continue
        glyph = original_cmap[int(icon["unicode"], 16)]
        free_glyphs[name] = glyph
        for alias in icon.get("aliases", {}).get("names", []):
            free_glyphs.setdefault(alias, glyph)

    definition = (WIDGET_TOOLS / "ElaWidgetToolsDef.h").read_text(encoding="utf-8-sig")
    enum = re.search(r"\benum IconName\s*\{([^}]+)\}", definition).group(1)
    codepoints = dict(re.findall(r"\b(\w+)\s*=\s*0x([0-9a-fA-F]+)", enum))
    active = (codepoints.keys() & active_symbols()) - {"None"}

    outlines = add_outlines(font)
    remapped = {}
    for name, codepoint in codepoints.items():
        if name == "None":
            continue
        key = FALLBACKS.get(name, re.sub(r"(?<!^)(?=[A-Z])", "-", name).lower())
        glyph = outlines.get(name) or free_glyphs.get(key)
        if glyph:
            remapped[int(codepoint, 16)] = glyph
        elif name in active:
            raise ValueError(f"No bundled symbol for active icon {name}")

    subsetter = subset.Subsetter()
    subsetter.populate(glyphs=remapped.values())
    subsetter.subset(font)
    font["cmap"].tables = []
    for platform, encoding in ((0, 3), (3, 1)):
        cmap = CmapSubtable.newSubtable(4)
        cmap.platformID, cmap.platEncID, cmap.language = platform, encoding, 0
        cmap.cmap = remapped.copy()
        font["cmap"].tables.append(cmap)

    names = font["name"]
    names.names.clear()
    for platform, encoding, language in ((1, 0, 0), (3, 1, 0x409)):
        for name_id, name in {
            0: ("Copyright (c) 2024 Fonticons, Inc. (https://fontawesome.com). "
                "Additional outlines copyright (c) 2026 the Loom contributors."),
            1: "ElaAwesome",
            2: "Regular",
            3: "ElaAwesome-Regular-1.0",
            4: "ElaAwesome Regular",
            5: "Version 1.0",
            6: "ElaAwesome-Regular",
            13: "SIL Open Font License, Version 1.1",
            14: "https://openfontlicense.org/",
        }.items():
            names.setName(name, name_id, platform, encoding, language)

    output = WIDGET_TOOLS / "Font/WorkbenchSymbols.ttf"
    font.save(output)
    print(f"{output.name}: {len(remapped)} mapped codepoints, {len(active)} active symbols")


if __name__ == "__main__":
    parser = ArgumentParser(description="Build the Ela desktop's OFL symbol font")
    parser.add_argument("font", type=Path)
    parser.add_argument("icons", type=Path)
    args = parser.parse_args()
    rebuild(args.font, args.icons)
