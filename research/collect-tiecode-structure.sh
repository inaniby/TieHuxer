#!/bin/sh
# collect-tiecode-structure.sh
# Read-only collector for the original Tiecode (/sdcard/Tiecode) layout.
# Collects: directory tree with sizes, small config files
# (project.json / plugins.json / program.json / .gitignore / libs.txt),
# entry sources (初始代码.t), and archive listings for .rmx/.apk/.tlb.
# Does NOT copy binaries, build outputs, or anything whose name looks
# like a token/secret/key. Nothing under /sdcard/Tiecode is modified.
#
# Usage (Termux):  sh collect-tiecode-structure.sh
# Output: /sdcard/Download/tiecode-structure-<timestamp>.tar.gz
# Review with: tar -tzf <file>   before uploading.

set -u

SRC="${TIECODE_SRC:-/sdcard/Tiecode}"
OUTDIR="${TIECODE_OUTDIR:-/sdcard/Download}"
[ -d "$OUTDIR" ] || OUTDIR="$HOME"
STAMP="$(date +%Y%m%d-%H%M%S)"
WORK="$(mktemp -d)"
ROOT="$WORK/tiecode-structure-$STAMP"
mkdir -p "$ROOT/files"
trap 'rm -rf "$WORK"' EXIT INT TERM

if [ ! -d "$SRC" ]; then
  echo "找不到目录: $SRC"
  echo "请确认原版结绳已运行过，且 Termux 有存储权限 (termux-setup-storage)。"
  exit 1
fi

echo "收集目录: $SRC"

# --- summary -------------------------------------------------------------
{
  echo "collected_at: $(date '+%Y-%m-%d %H:%M:%S %z')"
  echo "source: $SRC"
  echo "--- top level ---"
  ls -la "$SRC" 2>/dev/null
  for d in "$SRC"/*/; do
    [ -d "$d" ] || continue
    echo "--- $d ---"
    ls -la "$d" 2>/dev/null
  done
} > "$ROOT/summary.txt"

# --- full tree with sizes -------------------------------------------------
# type <TAB> size_bytes <TAB> path ; directories size = 0
if find "$SRC" -maxdepth 0 -printf '' >/dev/null 2>&1; then
  find "$SRC" -printf '%y\t%s\t%p\n' 2>/dev/null | sort -t "$(printf '\t')" -k3 > "$ROOT/tree.txt"
else
  find "$SRC" 2>/dev/null | sort > "$ROOT/tree.txt"
fi

# --- counts ---------------------------------------------------------------
{
  echo "total_entries: $(wc -l < "$ROOT/tree.txt" | tr -d ' ')"
  echo "--- by extension (files only, top 50) ---"
  awk -F'\t' '$1=="f"{n=$3; sub(/.*\./,"",n); if (n==$3) n="(none)"; c[n]++}
               END{for (k in c) print c[k], k}' "$ROOT/tree.txt" \
    | sort -rn | head -50
  echo "--- largest 50 files ---"
  awk -F'\t' '$1=="f"{print $2, $3}' "$ROOT/tree.txt" | sort -rn | head -50
} > "$ROOT/counts.txt"

# --- copy small config / entry files, mirroring relative paths ------------
: > "$ROOT/collected.txt"
: > "$ROOT/skipped.txt"

copy_small() {
  # $1 = path, $2 = max bytes
  rel="${1#$SRC/}"
  size="$(wc -c < "$1" | tr -d ' ')"
  case "$rel" in
    *[Tt]oken*|*[Ss]ecret*|*[Pp]assword*|*credentials*|*.keystore|*.jks|*.key|*.pem)
      echo "sensitive-name $rel" >> "$ROOT/skipped.txt"; return ;;
    */.git/*|*/build/*|*/.cache/*|*/cache/*)
      echo "build-or-cache $rel" >> "$ROOT/skipped.txt"; return ;;
  esac
  if [ "$size" -gt "$2" ]; then
    echo "too-big($size) $rel" >> "$ROOT/skipped.txt"; return
  fi
  if ! grep -Iq . "$1" 2>/dev/null; then
    echo "binary-or-empty $rel" >> "$ROOT/skipped.txt"; return
  fi
  mkdir -p "$ROOT/files/$(dirname "$rel")"
  cp "$1" "$ROOT/files/$rel"
  echo "$size $rel" >> "$ROOT/collected.txt"
}

# config files anywhere under the tree (256 KiB cap)
find "$SRC" -type f \( \
    -name 'project.json' -o -name 'plugins.json' -o -name 'program.json' \
    -o -name '.gitignore' -o -name 'libs.txt' -o -name '*.meta' \
    -o -name '*.properties' \) 2>/dev/null \
  | while IFS= read -r f; do copy_small "$f" 262144; done

# any other .json directly under a plugins/ directory (256 KiB cap)
find "$SRC" -type f -path '*/plugins/*.json' 2>/dev/null \
  | while IFS= read -r f; do
      rel="${f#$SRC/}"
      [ -f "$ROOT/files/$rel" ] || copy_small "$f" 262144
    done

# entry sources, to compare template shapes (64 KiB cap)
find "$SRC" -type f -name '初始代码.t' 2>/dev/null \
  | while IFS= read -r f; do copy_small "$f" 65536; done

sort -o "$ROOT/collected.txt" "$ROOT/collected.txt"
sort -o "$ROOT/skipped.txt" "$ROOT/skipped.txt"

# --- archives: listing + hash only, never the binary itself ---------------
{
  find "$SRC" -type f \( -name '*.rmx' -o -name '*.apk' -o -name '*.tlb' \
      -o -name '*.zip' -o -name '*.jar' -o -name '*.aar' \) 2>/dev/null \
  | sort | while IFS= read -r f; do
      echo "=== ${f#$SRC/} ==="
      echo "size: $(wc -c < "$f" | tr -d ' ')"
      if command -v sha256sum >/dev/null 2>&1; then
        echo "sha256: $(sha256sum "$f" | awk '{print $1}')"
      fi
      if command -v unzip >/dev/null 2>&1; then
        unzip -l "$f" 2>/dev/null | head -200
      else
        echo "(无 unzip，未列包内清单)"
      fi
      echo
    done
} > "$ROOT/archives.txt"

# --- pack -------------------------------------------------------------------
OUT="$OUTDIR/tiecode-structure-$STAMP.tar.gz"
tar -czf "$OUT" -C "$WORK" "tiecode-structure-$STAMP"
echo
echo "完成: $OUT"
echo "大小: $(wc -c < "$OUT" | tr -d ' ') 字节"
if command -v sha256sum >/dev/null 2>&1; then
  echo "sha256: $(sha256sum "$OUT" | awk '{print $1}')"
fi
echo "收录配置文件: $(wc -l < "$ROOT/collected.txt" | tr -d ' ') 个 (清单在包内 collected.txt)"
echo "上传前可检查: tar -tzf \"$OUT\""
