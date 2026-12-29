#!/usr/bin/env python3
"""Extract original 结绳 interface assets into TieHuxer resources.

Authorization: user reported 2026-12-17 that the 结绳 author allows using
the original resources (DECISIONS D-3). Scope is interface assets only:
icons, splash/template/empty images, welcome Lottie JSON and editor
theme .ref files. No original code/DEX/native libraries are extracted.

Vector drawables (binary XML in the APK) are converted to SVG via
aapt2 dump xmltree; theme-attribute fills (?textColorPrimary etc.)
become currentColor so the app can tint per theme/selection state.
Raster/Lottie/template files are copied byte-for-byte.

Usage: extract-original-assets.py <original.apk> [aapt2]
Writes resources/images/*, resources/raw/anim/*, resources/raw/themes/*
and prints a provenance table (also saved by the caller if wanted).
"""
import base64
import hashlib
import json
import re
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IMAGES = ROOT / "resources" / "images"
ANIM = ROOT / "resources" / "raw" / "anim"
THEMES = ROOT / "resources" / "raw" / "themes"

# Vector drawable resource names -> SVG file stem (same name).
VECTORS = [
    "ic_search", "ic_arrow_right", "ic_arrow_down", "ic_arrow_to_right",
    "ic_main_bottom_menu_add", "ic_main_bottom_menu_compass",
    "ic_main_bottom_menu_help", "ic_main_bottom_menu_plugin",
    "ic_main_bottom_menu_setting", "ic_main_bottom_menu_user",
    "ic_main_bottom_menu_web", "ic_main_bottom_menu_donate",
    "ic_main_bottom_menu_plugin_install",
    "ic_domain_menu", "ic_domain_run", "ic_domain_edit", "ic_domain_dots",
    "ic_domain_config", "ic_domain_menu_save",
    "ic_edit_operation_undo", "ic_edit_operation_find",
    "ic_tab_close", "ic_project_type_default", "ic_directory",
    "ic_file_text", "ic_file_unknown", "ic_file_layout", "ic_file_json",
    "ic_file_xml", "ic_file_zip", "ic_file_png", "ic_file_markdown",
    "ic_file_java", "ic_file_gitignore",
    "ic_main_bottom_menu_ticket", "ic_ignore_case", "ic_regex",
    "ic_find_prev", "ic_find_next", "ic_domain_menu_backup",
    "ic_domain_menu_share", "ic_domain_menu_open", "ic_domain_menu_color",
    "ic_domain_menu_path", "ic_domain_menu_logcat", "ic_domain_menu_delete",
    "ic_edit_operation_redo", "ic_edit_operation_copy",
    "ic_edit_operation_delete", "ic_edit_operation_paste",
    "ic_edit_operation_replace", "ic_edit_operation_format",
    "ic_editor_action_rename",
    # 界面校准轮 (2026-12-17): editor dots menu, structure drawer,
    # project card badge, log clear, plugin dots.
    "ic_domain_switch_to_nav", "ic_domain_menu_build_log",
    "ic_domain_menu_git", "ic_domain_menu_pctrl",
    "ic_domain_menu_toolbox", "ic_project_framework_lib",
    "ic_menu_tiecode_lib_gen", "ic_project_framework_console",
    "ic_project_framework_app", "ic_tiecode_file_source",
    "ic_tiecode_lib_dir", "ic_domain_toolpage_log_clear",
    "ic_menu_plugin_dots",
    # 编辑器长按菜单 + 补全类型图标 (2026-12-17 校准轮续).
    "ic_editor_action_gotodef", "ic_editor_action_reference",
    "ic_editor_action_symbol", "ic_editor_action_source",
    "ic_menu_tiecode_layout_design", "ic_menu_tiecode_event_add",
    "ic_class_symbol",
]
# Raster drawable/mipmap resource names -> PNG file stem. Highest density
# variant wins (xxxhdpi), matching reference/extracted/ practice.
RASTERS = [
    "ic_splash", "ic_splash_land", "ic_main_project_empty",
    "ic_content_no_file", "ic_box_blue", "ic_box_green",
    "ic_box_light_blue", "ic_box_pink", "ic_box_red",
    # Topic/hot selectors: only the unselected (common) PNG is shipped;
    # the selected (new) variants are 3471x3471 / ~612KB for a 30dp slot.
    "ic_main_top_topic_common", "ic_main_top_hot_common",
]
MIPMAPS = ["ic_launcher"]
# assets/ paths copied byte-for-byte: (apk path, destination)
COPIES = [
    ("assets/anim/welcome.json", ANIM / "welcome.json"),
    ("assets/anim/welcome_page1.json", ANIM / "welcome_page1.json"),
    ("assets/anim/welcome_page3.json", ANIM / "welcome_page3.json"),
    ("assets/anim/welcome_page4.json", ANIM / "welcome_page4.json"),
    ("assets/anim/welcome_page5.json", ANIM / "welcome_page5.json"),
    ("assets/themes/editor-light.ref", THEMES / "editor-light.ref"),
    ("assets/themes/editor-dark.ref", THEMES / "editor-dark.ref"),
    ("assets/templates/project/android/tieapp_default.png",
     IMAGES / "tieapp_default.png"),
    ("assets/templates/project/android/tieapp_newuser_default/tieapp_new_default.png",
     IMAGES / "tieapp_new_default.png"),
    ("assets/templates/project/android/tieapp_olduser_default/tieapp_old_default.png",
     IMAGES / "tieapp_old_default.png"),
    ("assets/templates/project/android/tieapp_olduser_md/tieapp_old_md.png",
     IMAGES / "tieapp_old_md.png"),
]
# Deliberately not extracted: assets/anim/welcome2.json (1,010,485 B,
# layout visibility=invisible in activity_welcome; code toggling unknown)
# and assets/anim/day2night.json (theme-switch dialog not implemented).
# Both are interface assets and may be added later under the same grant.

DENSITY_RANK = {"ldpi": 0, "mdpi": 1, "hdpi": 2, "xhdpi": 3,
                "xxhdpi": 4, "xxxhdpi": 5, "anydpi": 6, "": 3}


def resource_files(aapt2, apk):
    """Map (type, name) -> [(density, apk path)] from aapt2 dump."""
    out = subprocess.run([aapt2, "dump", "resources", apk],
                         capture_output=True, text=True, check=True).stdout
    result = {}
    current = None
    for line in out.splitlines():
        m = re.match(r"\s*resource 0x[0-9a-f]+ (\w+)/(\S+)", line)
        if m:
            current = (m.group(1), m.group(2))
            result.setdefault(current, [])
            continue
        m = re.match(r"\s*\(([^)]*)\) \(file\) (\S+) type=", line)
        if m and current:
            result[current].append((m.group(1), m.group(2)))
    return result


def color_value(resources_text, ref):
    """Resolve @0x7f06xxxx to its default #aarrggbb, else None."""
    m = re.search(r"resource " + re.escape(ref) + r" color/\S+\n\s+\(\) (\S+)",
                  resources_text)
    if not m:
        return None
    value = m.group(1)
    if value.startswith("@color/"):
        name = value[len("@color/"):]
        m2 = re.search(r"resource 0x[0-9a-f]+ color/" + re.escape(name) +
                       r"\n\s+\(\) (#\S+)", resources_text)
        return m2.group(1) if m2 else None
    return value if value.startswith("#") else None


def svg_color(value, resources_text):
    """Android fillColor -> (svg fill, opacity or None)."""
    if value.startswith("?"):  # theme attribute -> tintable
        return "currentColor", None
    if value.startswith("@"):
        value = color_value(resources_text, value[1:]) or "#ff000000"
    if re.fullmatch(r"#[0-9a-fA-F]{8}", value):
        alpha = int(value[1:3], 16) / 255.0
        return "#" + value[3:], (None if alpha >= 0.999 else f"{alpha:.3f}")
    return value, None


# Tree disclosure arrows carry a literal black/white fill in the APK and
# are tinted by original code at runtime; emit currentColor so the app
# can tint them per theme like the original does.
TINTABLE = {"ic_arrow_right", "ic_arrow_down",
            "ic_domain_toolpage_log_clear"}


def vector_to_svg(aapt2, apk, apk_path, resources_text, name=""):
    out = subprocess.run([aapt2, "dump", "xmltree", apk, "--file", apk_path],
                         capture_output=True, text=True, check=True).stdout
    viewport_w = viewport_h = "1024"
    paths = []
    current = None
    for line in out.splitlines():
        m = re.search(r":viewportWidth\(0x[0-9a-f]+\)=(\S+)", line)
        if m:
            viewport_w = m.group(1)
        m = re.search(r":viewportHeight\(0x[0-9a-f]+\)=(\S+)", line)
        if m:
            viewport_h = m.group(1)
        if re.search(r"E: (path|group|clip-path) ", line):
            kind = re.search(r"E: (\S+) ", line).group(1)
            if kind != "path":
                raise SystemExit(f"{apk_path}: unsupported <{kind}> in vector")
            current = {}
            paths.append(current)
            continue
        if current is None:
            continue
        m = re.search(r":(fillColor|strokeColor)\(0x[0-9a-f]+\)=(\S+)", line)
        if m:
            current[m.group(1)] = m.group(2)
        m = re.search(r':pathData\(0x[0-9a-f]+\)="(.*)" \(Raw:', line)
        if m:
            current["pathData"] = m.group(1)
        for attr in ("fillAlpha", "strokeAlpha", "strokeWidth",
                     "strokeLineCap", "strokeLineJoin", "fillType"):
            m = re.search(r":" + attr + r"\(0x[0-9a-f]+\)=(\S+)", line)
            if m:
                current[attr] = m.group(1)
    body = []
    for path in paths:
        attrs = [f'd="{path["pathData"]}"']
        fill, opacity = svg_color(path.get("fillColor", "#ff000000"),
                                  resources_text)
        if name in TINTABLE:
            fill, opacity = "currentColor", None
        attrs.append(f'fill="{fill}"')
        alpha = path.get("fillAlpha")
        if alpha and float(alpha) < 0.999:
            opacity = alpha
        if opacity:
            attrs.append(f'fill-opacity="{opacity}"')
        if path.get("fillType") in ("1", "evenOdd"):
            attrs.append('fill-rule="evenodd"')
        if "strokeColor" in path:
            stroke, s_opacity = svg_color(path["strokeColor"], resources_text)
            attrs.append(f'stroke="{stroke}"')
            if s_opacity:
                attrs.append(f'stroke-opacity="{s_opacity}"')
            if "strokeWidth" in path:
                attrs.append(f'stroke-width="{path["strokeWidth"]}"')
            cap = {"0": "butt", "1": "round", "2": "square"}.get(
                path.get("strokeLineCap", ""))
            if cap:
                attrs.append(f'stroke-linecap="{cap}"')
            join = {"0": "miter", "1": "round", "2": "bevel"}.get(
                path.get("strokeLineJoin", ""))
            if join:
                attrs.append(f'stroke-linejoin="{join}"')
        body.append("  <path " + " ".join(attrs) + "/>")
    return ('<svg xmlns="http://www.w3.org/2000/svg" '
            f'viewBox="0 0 {viewport_w} {viewport_h}">\n'
            + "\n".join(body) + "\n</svg>\n")


def main():
    apk = sys.argv[1]
    aapt2 = sys.argv[2] if len(sys.argv) > 2 else "aapt2"
    for directory in (IMAGES, ANIM, THEMES):
        directory.mkdir(parents=True, exist_ok=True)
    resources = resource_files(aapt2, apk)
    resources_text = subprocess.run(
        [aapt2, "dump", "resources", apk],
        capture_output=True, text=True, check=True).stdout
    rows = []

    def record(dest, source, data):
        dest.write_bytes(data)
        rows.append((str(dest.relative_to(ROOT)), source, len(data),
                     hashlib.sha256(data).hexdigest()[:12]))

    with zipfile.ZipFile(apk) as zf:
        for name in VECTORS:
            variants = resources[("drawable", name)]
            apk_path = variants[0][1]
            svg = vector_to_svg(aapt2, apk, apk_path, resources_text, name)
            record(IMAGES / f"{name}.svg",
                   f"drawable/{name} ({apk_path}, vector->SVG)",
                   svg.encode())
        for type_name, names in (("drawable", RASTERS), ("mipmap", MIPMAPS)):
            for name in names:
                variants = sorted(
                    resources[(type_name, name)],
                    key=lambda v: DENSITY_RANK.get(v[0], 3))
                density, apk_path = variants[-1]
                record(IMAGES / f"{name}.png",
                       f"{type_name}/{name} ({density} {apk_path})",
                       zf.read(apk_path))
        for apk_path, dest in COPIES:
            record(dest, apk_path, zf.read(apk_path))
        # welcome_page2.json is 9 embedded-image layers; Lib-Lottie
        # ignores image layers (device-verified black frame), so ship
        # the embedded PNG statically instead of the JSON. The shipped
        # file is downscaled to 788px wide with ffmpeg after extraction.
        page2 = json.loads(zf.read("assets/anim/welcome_page2.json"))
        embedded = next(a["p"] for a in page2["assets"]
                        if a.get("p", "").startswith("data:"))
        record(IMAGES / "welcome_page2.png",
               "assets/anim/welcome_page2.json embedded image asset",
               base64.b64decode(embedded.split(",", 1)[1]))

    print("| 工程内路径 | 原版来源 | 字节 | sha256 前12 |")
    print("|---|---|---:|---|")
    total = 0
    for dest, source, size, sha in rows:
        total += size
        print(f"| `{dest}` | {source} | {size} | {sha} |")
    print(f"\n共 {len(rows)} 个文件，{total} B（未压缩）。")


if __name__ == "__main__":
    main()
