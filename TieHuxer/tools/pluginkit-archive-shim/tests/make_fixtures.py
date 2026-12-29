#!/usr/bin/env python3
"""Build ZIP fixtures for the Archive shim host tests with zipfile.

Usage: make_fixtures.py <output-dir>
"""
import os
import struct
import sys
import warnings
import zipfile


def write_zip(path, entries, compression=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(path, "w", compression) as zf:
        for name, data in entries:
            zf.writestr(name, data)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    join = lambda name: os.path.join(out, name)

    # Mixed stored/deflated, nested paths, a directory entry, an empty
    # deflated file, and a bundle.json shaped like a PluginKit bundle.
    with zipfile.ZipFile(join("basic.zip"), "w") as zf:
        zf.writestr("bundle.json", '{"schema_version": 1}', compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("targets/", "", compress_type=zipfile.ZIP_STORED)
        zf.writestr("targets/android-arm64", b"\x7fELF" + b"A" * 5000,
                    compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("readme.txt", "stored text\n", compress_type=zipfile.ZIP_STORED)
        zf.writestr("empty.bin", b"", compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("deep/nested/dir/file.txt", "nested\n", compress_type=zipfile.ZIP_DEFLATED)

    # Real .hpk shape: explicit target directory entry plus files under it.
    with zipfile.ZipFile(join("hpk.zip"), "w") as zf:
        zf.writestr("bundle.json", '{"schema_version": 1}', compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("targets/android-arm64-v8a/", "", compress_type=zipfile.ZIP_STORED)
        zf.writestr("targets/android-arm64-v8a/plugin.json", '{"id": "x"}',
                    compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr("targets/android-arm64-v8a/plugin.so", b"\x7fELF" + b"B" * 2000,
                    compress_type=zipfile.ZIP_DEFLATED)

    # ZIP64 extra fields on a small archive.
    with zipfile.ZipFile(join("zip64.zip"), "w", zipfile.ZIP_DEFLATED) as zf:
        info = zipfile.ZipInfo("big-ish.bin")
        with zf.open(info, "w", force_zip64=True) as fh:
            fh.write(b"Z" * 100000)

    # Duplicate entry paths (zipfile warns but writes them).
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        write_zip(join("duplicate.zip"), [("a.txt", "one"), ("a.txt", "two")])

    # File doubling as a parent directory.
    write_zip(join("file-dir-conflict.zip"), [("a", "file"), ("a/b.txt", "child")])

    for name, entry in [
        ("unsafe-dotdot.zip", "../escape.txt"),
        ("unsafe-nested-dotdot.zip", "ok/../../escape.txt"),
        ("unsafe-absolute.zip", "/etc/passwd"),
        ("unsafe-backslash.zip", "dir\\file.txt"),
        ("unsafe-drive.zip", "C:/windows/evil.txt"),
        ("unsafe-dot-segment.zip", "./file.txt"),
        ("unsafe-empty-segment.zip", "dir//file.txt"),
    ]:
        write_zip(join(name), [(entry, "x")])

    # Unix symlink entry.
    with zipfile.ZipFile(join("symlink.zip"), "w") as zf:
        info = zipfile.ZipInfo("link.txt")
        info.create_system = 3  # Unix
        info.external_attr = 0o120777 << 16
        zf.writestr(info, "/etc/passwd")

    # Unix fifo entry.
    with zipfile.ZipFile(join("fifo.zip"), "w") as zf:
        info = zipfile.ZipInfo("pipe")
        info.create_system = 3
        info.external_attr = 0o010644 << 16
        zf.writestr(info, "")

    # Unsupported compression method (bzip2 = 12) when available.
    try:
        write_zip(join("bzip2.zip"), [("data.txt", "bz" * 100)], zipfile.ZIP_BZIP2)
    except (RuntimeError, NotImplementedError):
        pass

    # CRC corruption: flip one byte of a stored entry's data.
    write_zip(join("crc.zip"), [("data.txt", "0123456789abcdef")], zipfile.ZIP_STORED)
    with open(join("crc.zip"), "r+b") as fh:
        blob = bytearray(fh.read())
        at = blob.index(b"0123456789abcdef")
        blob[at] ^= 0xFF
        fh.seek(0)
        fh.write(blob)

    # Many small entries for max_entries, and one larger entry for budgets.
    write_zip(join("many.zip"), [(f"f{i}.txt", "x") for i in range(20)])
    write_zip(join("budget.zip"), [("a.bin", b"A" * 1000), ("b.bin", b"B" * 1000),
                                   ("c.bin", b"C" * 1000)])

    # Not a ZIP at all, and a truncated ZIP.
    with open(join("notzip.bin"), "wb") as fh:
        fh.write(b"this is not a zip archive, just some text padding....")
    with open(join("basic.zip"), "rb") as fh:
        blob = fh.read()
    with open(join("truncated.zip"), "wb") as fh:
        fh.write(blob[: len(blob) // 2])

    # Empty archive (EOCD only).
    with zipfile.ZipFile(join("empty.zip"), "w"):
        pass

    print(f"fixtures written to {out}")


if __name__ == "__main__":
    main()
