#!/usr/bin/env python3
"""Generate an interactive HTML preview from the pinned Adamz TWRP UI patches.

Reads only the added (`+`) lines of 0002-adamz-dashboard-theme.patch and
0003-adamz-landscape-dashboard.patch so the preview reflects the exact pages,
placements, glass attributes, variables and actions staged for TWRP.

Base TWRP variables that are not modified by the patches (indent, center_x,
content_width, header text positions) are reconstructed from the four target
screen geometries and listed in BASE_VARS below.

Usage: python3 ui/adamz/render_preview.py
"""
from __future__ import annotations

import json
import re
import xml.etree.ElementTree as ET
from pathlib import Path

HERE = Path(__file__).resolve().parent
PATCHES = [
    HERE / "patches" / "0002-adamz-dashboard-theme.patch",
    HERE / "patches" / "0003-adamz-landscape-dashboard.patch",
    HERE / "patches" / "0009-adamz-logs-center.patch",
]
OUT = HERE / "preview.html"
PROFILES = ("portrait_hdpi", "portrait_mdpi", "landscape_hdpi", "landscape_mdpi")
PAGE_NAMES = ("main2", "adamz_appearance", "adamz_logs")

# Reconstructed from the upstream TWRP base ui.xml layout geometry. Every patched
# placement resolves cleanly inside these bounds (dock buttons, content width, center).
BASE_VARS = {
    "portrait_hdpi": dict(W=1080, H=1920, indent=72, center_x=540, content_width=936,
                          col1_x_header=96, row3_header_y=96, row4_header_y=164, row1a_y=296,
                          dpi="hdpi"),
    "portrait_mdpi": dict(W=480, H=800, indent=30, center_x=240, content_width=420,
                          col1_x_header=48, row3_header_y=34, row4_header_y=80, row1a_y=130,
                          dpi="mdpi"),
    "landscape_hdpi": dict(W=1920, H=1080, indent=60, center_x=960, content_width=1800,
                           col1_x_header=120, row3_header_y=54, row4_header_y=128, row1a_y=220,
                           dpi="hdpi"),
    "landscape_mdpi": dict(W=800, H=480, indent=30, center_x=400, content_width=740,
                           col1_x_header=40, row3_header_y=20, row4_header_y=50, row1a_y=90,
                           dpi="mdpi"),
}
VAR_RE = re.compile(r'<variable\s+name="([^"]+)"\s+value="([^"]+)"')


def parse_patches() -> dict:
    data = {p: {"vars": {}, "pages": {}} for p in PROFILES}
    for patch in PATCHES:
        current_profile = None
        common_target = None
        current_page = None
        page_lines: list[str] = []
        for raw in patch.read_text(encoding="utf-8").splitlines():
            if raw.startswith("diff --git "):
                m = re.search(r"a/gui/theme/(\S+)", raw)
                path = m.group(1) if m else ""
                if path.endswith("/ui.xml") and path.split("/")[0] in data:
                    current_profile = path.split("/")[0]
                    common_target = None
                elif path in ("common/portrait.xml", "common/landscape.xml"):
                    current_profile = "common"
                    common_target = "portrait" if "portrait" in path else "landscape"
                else:
                    current_profile = None
                    common_target = None
                current_page = None
                page_lines = []
                continue
            if current_profile == "common":
                if not raw.startswith("+"):
                    continue
                line = raw[1:]
                m = re.search(r'<page name="([^"]+)"', line)
                if m:
                    current_page = m.group(1)
                    page_lines = [line.strip()]
                    continue
                if current_page in PAGE_NAMES:
                    page_lines.append(line.strip())
                    if "</page>" in line:
                        target = common_target
                        for suffix in ("hdpi", "mdpi"):
                            profile = f"{target}_{suffix}"
                            data[profile]["pages"][current_page] = "\n".join(page_lines)
                        current_page = None
                        page_lines = []
                continue
            if current_profile in data and raw.startswith("+") and not raw.startswith("+++"):
                m = VAR_RE.search(raw)
                if m:
                    data[current_profile]["vars"][m.group(1)] = m.group(2)
    return data


def element_to_dict(el: ET.Element) -> dict:
    node = {"tag": el.tag}
    if el.attrib:
        node["attrs"] = dict(el.attrib)
    if el.text and el.text.strip():
        node["text"] = el.text.strip()
    kids = [element_to_dict(c) for c in el]
    if kids:
        node["children"] = kids
    return node


def main() -> None:
    parsed = parse_patches()
    for profile in PROFILES:
        assert parsed[profile]["vars"], f"no variables parsed for {profile}"
        for page in PAGE_NAMES:
            assert parsed[profile]["pages"].get(page), f"missing {page} for {profile}"
    payload = {
        "profiles": {
            p: {
                "base": BASE_VARS[p],
                "vars": parsed[p]["vars"],
                "pages": {
                    name: element_to_dict(ET.fromstring(f"<root>{parsed[p]['pages'][name]}</root>"))
                    for name in PAGE_NAMES
                },
                "xml": parsed[p]["pages"],
            }
            for p in PROFILES
        }
    }
    template = (HERE / "preview_template.html").read_text(encoding="utf-8")
    OUT.write_text(
        template.replace("__PAYLOAD__", json.dumps(payload, separators=(",", ":"))),
        encoding="utf-8",
    )
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
