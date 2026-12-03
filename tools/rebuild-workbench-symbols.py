from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re

from fontTools import subset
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
    "BellExclamation": "triangle-exclamation",
    "CalendarRange": "calendar-days",
    "Dash": "minus",
    "GearComplex": "gears",
    "KnifeKitchen": "utensils",
    "ListTree": "sitemap",
    "MoonStars": "moon",
    "Sidebar": "table-columns",
    "SunBright": "sun",
}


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

    remapped = {}
    for name, codepoint in codepoints.items():
        if name == "None":
            continue
        key = FALLBACKS.get(name, re.sub(r"(?<!^)(?=[A-Z])", "-", name).lower())
        glyph = free_glyphs.get(key)
        if glyph:
            remapped[int(codepoint, 16)] = glyph
        elif name in active:
            raise ValueError(f"No Free Solid symbol for active icon {name}")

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
            0: "Copyright (c) 2024 Fonticons, Inc. (https://fontawesome.com)",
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
