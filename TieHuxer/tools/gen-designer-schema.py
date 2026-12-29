#!/usr/bin/env python3
"""Generate src/designer/designer_schema.inc.h from the basic-library
（安卓基本库） rope sources.

P4a: the designer property/event schema is scanned from the library
sources, never hand-written (research P4-DESIGNER-RESEARCH §5.2/§6.2,
mirroring the original's nativeScanUIClasses).  Re-run when the
library changes:

    python3 tools/gen-designer-schema.py <stdlib-t/组件 dir>

Default source dir: ~/workspace/projects/Aster/stdlib-t/组件
(the compiler repo checkout this host builds payloads from).

Scanned declarations, per class:
  - 类 <name> [: <base>]
  - 属性写 <name>(<param>: <type>)          writable property
  - @布局属性 方法 <name>(<comp>, <p>: <type>)  parent-layout channel
  - 定义事件 <name>(<params>) [: <ret>]     virtual event
  - @虚拟事件 方法 <name>(...)               virtual event (创建完毕）
  - @静态 常量 <name> : <type> [= <int>]     enum members
@code..@end Java fragments, comments and strings are skipped.
"""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else \
    Path.home() / "workspace/projects/Aster/stdlib-t/组件"
OUT = Path(__file__).resolve().parent.parent / \
    "src/designer/designer_schema.inc.h"


def strip_noise(text: str) -> str:
    """Blank out @code..@end, /* */, // and "..." / [[...]] so the
    declaration regexes cannot match inside them.  Newlines kept."""
    out = []
    i, n = 0, len(text)
    while i < n:
        if text.startswith("@code", i) and \
                (i + 5 >= n or not (text[i + 5].isalnum() or text[i + 5] == "_")):
            end = text.find("@end", i + 5)
            end = n if end < 0 else end + 4
            out.append("".join("\n" if c == "\n" else " " for c in text[i:end]))
            i = end
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append("".join("\n" if c == "\n" else " " for c in text[i:end]))
            i = end
        elif text.startswith("//", i):
            end = text.find("\n", i)
            end = n if end < 0 else end
            out.append(" " * (end - i))
            i = end
        elif text.startswith("[[", i):
            end = text.find("]]", i + 2)
            end = n if end < 0 else end + 2
            out.append("".join("\n" if c == "\n" else " " for c in text[i:end]))
            i = end
        elif text[i] == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            j = min(n, j + 1)
            out.append(" " * (j - i))
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


IDENT = r"[^\s:：(),，{}=]+"
CLASS_RE = re.compile(r"(?m)^[ \t]*类[ \t]+(" + IDENT + r")"
                      r"(?:[ \t]*[:：][ \t]*(" + IDENT + r"))?")
PROP_RE = re.compile(r"属性写[ \t]+(" + IDENT + r")[ \t]*\([ \t]*" +
                     IDENT + r"[ \t]*[:：][ \t]*(" + IDENT + r")")
LAYOUT_PROP_RE = re.compile(
    r"@布局属性[ \t]*\n[ \t]*方法[ \t]+(" + IDENT + r")[ \t]*\([^,，)]*[,，]"
    r"[ \t]*" + IDENT + r"[ \t]*[:：][ \t]*(" + IDENT + r")")
EVENT_RE = re.compile(r"定义事件[ \t]+(" + IDENT + r")[ \t]*\(([^)]*)\)"
                      r"(?:[ \t]*[:：][ \t]*(" + IDENT + r"))?")
VIRTUAL_EVENT_RE = re.compile(
    r"@虚拟事件[ \t]*\n[ \t]*方法[ \t]+(" + IDENT + r")[ \t]*\(([^)]*)\)"
    r"(?:[ \t]*[:：][ \t]*(" + IDENT + r"))?")
CONST_RE = re.compile(r"@静态[ \t]*\n[ \t]*常量[ \t]+(" + IDENT + r")"
                      r"[ \t]*[:：][ \t]*(" + IDENT + r")"
                      r"(?:[ \t]*=[ \t]*(-?\d+))?")


def parse_params(raw: str):
    params = []
    for part in re.split(r"[,，]", raw):
        part = part.strip()
        if not part:
            continue
        m = re.match(r"(" + IDENT + r")[ \t]*[:：][ \t]*(" + IDENT + r")", part)
        if m:
            params.append((m.group(1), m.group(2)))
    return params


def main() -> int:
    files = sorted(SRC.glob("*.t"))
    if not files:
        print(f"no .t files under {SRC}", file=sys.stderr)
        return 1
    classes = []          # (name, base, file)
    props = []            # (owner, name, type)
    layout_props = []     # (owner, name, type)
    events = []           # (owner, name, params, ret)
    consts = []           # (owner, name, type, value-or-None)
    for path in files:
        text = strip_noise(path.read_text(encoding="utf-8", errors="replace"))
        marks = [(m.start(), m.group(1), m.group(2) or "")
                 for m in CLASS_RE.finditer(text)]
        for _, name, base in marks:
            classes.append((name, base, path.name))

        def owner_at(pos):
            owner = ""
            for start, name, _ in marks:
                if start <= pos:
                    owner = name
                else:
                    break
            return owner

        for m in PROP_RE.finditer(text):
            if owner_at(m.start()):
                props.append((owner_at(m.start()), m.group(1), m.group(2)))
        for m in LAYOUT_PROP_RE.finditer(text):
            if owner_at(m.start()):
                layout_props.append(
                    (owner_at(m.start()), m.group(1), m.group(2)))
        for m in EVENT_RE.finditer(text):
            if owner_at(m.start()):
                events.append((owner_at(m.start()), m.group(1),
                               parse_params(m.group(2)), m.group(3) or ""))
        for m in VIRTUAL_EVENT_RE.finditer(text):
            if owner_at(m.start()):
                events.append((owner_at(m.start()), m.group(1),
                               parse_params(m.group(2)), m.group(3) or ""))
        for m in CONST_RE.finditer(text):
            if owner_at(m.start()):
                consts.append((owner_at(m.start()), m.group(1), m.group(2),
                               m.group(3)))

    def dedup(rows, key):
        seen, out = set(), []
        for row in rows:
            if key(row) not in seen:
                seen.add(key(row))
                out.append(row)
        return out

    classes = dedup(classes, lambda r: r[0])
    props = dedup(props, lambda r: (r[0], r[1]))
    layout_props = dedup(layout_props, lambda r: (r[0], r[1]))
    events = dedup(events, lambda r: (r[0], r[1]))
    consts = dedup(consts, lambda r: (r[0], r[1]))

    def esc(s):
        return s.replace("\\", "\\\\").replace('"', '\\"')

    lines = []
    lines.append("// GENERATED by tools/gen-designer-schema.py -- do not edit.")
    lines.append(f"// Source: basic-library 组件 sources ({len(files)} files,"
                 f" {SRC.name}/).")
    lines.append(f"// {len(classes)} classes, {len(props)} writable-property"
                 f" declarations ({len({p[1] for p in props})} unique names),")
    lines.append(f"// {len(layout_props)} layout-property declarations"
                 f" ({len({p[1] for p in layout_props})} unique names),")
    lines.append(f"// {len(events)} event declarations"
                 f" ({len({e[1] for e in events})} unique names),"
                 f" {len(consts)} static constants.")
    lines.append("")
    lines.append("inline constexpr SchemaClass kSchemaClasses[] = {")
    for name, base, _ in classes:
        lines.append(f'    {{"{esc(name)}", "{esc(base)}"}},')
    lines.append("};")
    lines.append("inline constexpr SchemaProp kSchemaProps[] = {")
    for owner, name, typ in props:
        lines.append(f'    {{"{esc(owner)}", "{esc(name)}", "{esc(typ)}"}},')
    lines.append("};")
    lines.append("inline constexpr SchemaProp kSchemaLayoutProps[] = {")
    for owner, name, typ in layout_props:
        lines.append(f'    {{"{esc(owner)}", "{esc(name)}", "{esc(typ)}"}},')
    lines.append("};")
    lines.append("inline constexpr SchemaEvent kSchemaEvents[] = {")
    for owner, name, params, ret in events:
        joined = ", ".join(f"{n}: {t}" for n, t in params)
        lines.append(f'    {{"{esc(owner)}", "{esc(name)}",'
                     f' "{esc(joined)}", "{esc(ret)}"}},')
    lines.append("};")
    lines.append("inline constexpr SchemaConst kSchemaConsts[] = {")
    for owner, name, typ, value in consts:
        lines.append(f'    {{"{esc(owner)}", "{esc(name)}", "{esc(typ)}",'
                     f' {value if value is not None else 0},'
                     f' {"true" if value is not None else "false"}}},')
    lines.append("};")
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{OUT}: {len(classes)} classes, {len(props)} props"
          f" ({len({p[1] for p in props})} unique),"
          f" {len(layout_props)} layout props"
          f" ({len({p[1] for p in layout_props})} unique),"
          f" {len(events)} events ({len({e[1] for e in events})} unique),"
          f" {len(consts)} consts")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
