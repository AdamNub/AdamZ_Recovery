#!/usr/bin/env python3
"""Generate 0009-adamz-logs-center.patch from the pinned dashboard patches.

Reuses the exact glass geometry of the patched main2 page for the Logs Center
page and rewrites the dock Logs action from adamz_workflow to page navigation.
Hunks use zero context (--unidiff-zero) with exact post-0002/0003 line numbers.
"""
from __future__ import annotations

import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
PATCHES = [
    (HERE / "patches" / "0002-adamz-dashboard-theme.patch", "common/portrait.xml"),
    (HERE / "patches" / "0003-adamz-landscape-dashboard.patch", "common/landscape.xml"),
]
OUT = HERE / "patches" / "0009-adamz-logs-center.patch"

GLASS = ('<glass radius="%adamz_corner_radius%" blur="%adamz_blur_radius%" '
         'tint="#191E2BB8" border="%accent_color_semitransparent%" '
         'highlight="%highlight_color%" shadow="#00000080" '
         'reduce_motion="%tw_adamz_reduce_motion%">')
PLACEMENT = '<placement x="{x}" y="{y}" w="{w}" h="{h}"/>'

# (label, workflow action) matching the 8 dashboard card slots.
CARDS = [
    ("All Events", "logs_all"),
    ("Errors / Critical", "logs_errors"),
    ("ROM Failures", "logs_rom"),
    ("Boot Sessions", "logs_sessions"),
    ("Search Text", "logs_search"),
    ("View Details", "logs_view"),
    ("Export JSON", "logs_export"),
    ("Return Home", ""),
]
DOCK = [("Home", "main"), ("Tools", "advanced"),
        ("Appearance", "adamz_appearance"), ("Logs", "adamz_logs")]


def added_lines(patch: Path, target_file: str) -> list[tuple[int, str]]:
    result: list[tuple[int, str]] = []
    current = None
    new_line = 0
    for raw in patch.read_text(encoding="utf-8").splitlines():
        if raw.startswith("diff --git "):
            m = re.search(r"a/gui/theme/(\S+)", raw)
            current = m.group(1) if m else None
            continue
        hunk = re.match(r"@@ -\d+(?:,\d+)? \+(\d+)(?:,\d+)? @@", raw)
        if hunk:
            new_line = int(hunk.group(1))
            continue
        if current != target_file or raw.startswith("+++") or raw.startswith("---"):
            continue
        if raw.startswith("+"):
            result.append((new_line, raw[1:]))
            new_line += 1
        elif raw.startswith(" "):
            new_line += 1
    return result


def locate(lines: list[tuple[int, str]]) -> tuple[int, int]:
    logs_line = next(n for n, s in lines if "adamz_dock4_x" in s and "<text>Logs</text>" in s)
    closes = [n for n, s in lines if s.strip() == "</page>"]
    assert len(closes) >= 2
    return logs_line, closes[-1]  # appearance page close


def build_page() -> list[str]:
    out = ['<page name="adamz_logs">', '<template name="page"/>',
           GLASS, PLACEMENT.format(x="%indent%", y="%adamz_header_y%",
                                   w="%content_width%", h="%adamz_header_height%"),
           '</glass>',
           '<text style="text_l"><placement x="%col1_x_header%" y="%row3_header_y%"/><text>Logs Center</text></text>',
           '<text style="text_m"><placement x="%col1_x_header%" y="%row4_header_y%"/>'
           '<text>Filter, inspect and export diagnostics</text></text>',
           '<text style="text_m_accent"><placement x="%indent%" y="%row1a_y%"/>'
           '<text>Offline-first  |  Redacted by default</text></text>']
    rows = ["%adamz_row2a_y%", "%adamz_row8_y%", "%adamz_row13a_y%", "%adamz_row19_y%"]
    for i, (label, action) in enumerate(CARDS):
        x = "%indent%" if i % 2 == 0 else "%center_x%"
        y = rows[i // 2]
        geom = PLACEMENT.format(x=x, y=y, w="%adamz_card_width%", h="%adamz_card_height%")
        out += [GLASS, geom, '</glass>']
        if action:
            out.append(f'<button style="adamz_main_button">{geom}<text>{label}</text>'
                       f'<action function="adamz_workflow">{action}</action></button>')
        else:
            out.append(f'<button style="adamz_main_button">{geom}<text>{label}</text>'
                       f'<action function="page">main</action></button>')
    dock_geom = PLACEMENT.format(x="%indent%", y="%adamz_dock_y%",
                                 w="%content_width%", h="%adamz_dock_height%")
    out += [GLASS, dock_geom, '</glass>']
    for i, (label, target) in enumerate(DOCK, start=1):
        geom = PLACEMENT.format(x=f"%adamz_dock{i}_x%", y="%adamz_dock_y%",
                                w="%adamz_dock_button_width%",
                                h="%adamz_dock_button_height%")
        out.append(f'<button style="adamz_dock_button">{geom}<text>{label}</text>'
                   f'<action function="page">{target}</action></button>')
    out.append('</page>')
    return out


def main() -> None:
    page_body = build_page()
    hunks: list[str] = []
    for patch, target in PATCHES:
        lines = added_lines(patch, target)
        logs_line, close_line = locate(lines)
        old_logs = next(s for n, s in lines if n == logs_line)
        new_logs = old_logs.replace('<action function="adamz_workflow">logs</action>',
                                    '<action function="page">adamz_logs</action>')
        assert new_logs != old_logs
        hunks.append(f"diff --git a/gui/theme/{target} b/gui/theme/{target}\n"
                     f"--- a/gui/theme/{target}\n+++ b/gui/theme/{target}\n")
        hunks.append(f"@@ -{logs_line} +{logs_line} @@\n-{old_logs}\n+{new_logs}\n")
        hunks.append(f"@@ -{close_line},0 +{close_line + 1},{len(page_body)} @@\n")
        hunks.append("".join("+" + line + "\n" for line in page_body))
    OUT.write_text("".join(hunks), encoding="utf-8")
    print(f"wrote {OUT} ({OUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
