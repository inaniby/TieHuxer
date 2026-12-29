# pluginkit-archive-shim — ZIP-only `HuxerUI::Archive`

TieHuxer's own implementation of the `<huxerui/archive.h>` surface that
Lib-PluginKit's `src/package_bundle.cpp` uses, written from the ZIP format
specification. It exists because Lib-Archive ships no LICENSE for its own
code, so it must not be linked or copied; nothing here is derived from it.
The only external dependency is zlib (raw inflate + CRC-32), linked as `z`.

## API surface (exactly what PluginKit uses)

```cpp
namespace huxerui::archive {
enum class ArchiveErrorCode { InvalidArchive, Unsupported, NotFound, UnsafePath,
                              DuplicateEntry, LimitExceeded, AlreadyExists, Io };
struct ArchiveError { ArchiveErrorCode code; std::string message; };
struct ArchiveReadOptions {
  std::size_t max_entries = 100000;
  std::uint64_t max_output_bytes = 1 GiB; // cumulative per reader, see below
};
class ArchiveReader {
public:
  static Result<ArchiveReader, ArchiveError> Open(const File&, ArchiveReadOptions = {});
  Result<Bytes, ArchiveError> ReadEntry(std::string_view path) const;
  Result<void, ArchiveError> ExtractEntries(std::span<const std::string_view> paths,
                                            const File& destination) const;
};
}
```

PluginKit maps `LimitExceeded` to its `PayloadTooLarge` and `Io` to its
`Io`; every other code becomes `InvalidPackage`.

## Semantics

- **ZIP only**, Stored and Deflate entries, ZIP64 central-directory extra
  fields and ZIP64 end records supported. Other compression methods,
  encryption and multi-disk archives report `Unsupported` (method/encryption
  are checked when an entry is used, so an unrelated entry cannot block
  reading `bundle.json`).
- **Open validates the whole entry table**: paths must be relative with no
  `..`, `.`, empty, NUL, backslash or control segments and no drive prefix;
  duplicate paths and file/directory conflicts are `DuplicateEntry`; Unix
  symlink and other non-regular entries (from external attributes) are
  `UnsafePath`; more than `max_entries` entries is `LimitExceeded`.
- **`max_output_bytes` is a cumulative budget** for uncompressed bytes
  produced through one reader (successful `ReadEntry` calls plus files
  written by `ExtractEntries`). An operation whose declared output exceeds
  the remaining budget fails with `LimitExceeded` before decompressing or
  writing. This matches PluginKit's use: a 64 KiB budget for reading
  `bundle.json`, and the default 1 GiB budget scaled by target count for
  extraction. Entry data is streamed through inflate, so compressed size
  never needs a matching allocation; CRC-32 is always verified.
- **ExtractEntries** preserves relative paths, creates intermediate
  directories, and never overwrites: all destinations are preflighted
  (existing file, symlinked parent, or symlinked destination root fails the
  whole call before anything is written), and files are created with
  exclusive-create semantics. Archive permissions are not applied. A failure
  part-way through writing leaves already-written entries in place.
- The archive is read via the local path behind `huxerui::File`
  (`File::Path()`), on demand; the file must stay put while a reader is in
  use. Provider-backed entries without a local path and the Web virtual
  file system are not supported. A reader is not thread-safe (the budget is
  mutable state).

## Wiring into PluginKit

PluginKit already accepts a local Archive checkout:

```
-DHPK_ARCHIVE_SOURCE_DIR=<...>/TieHuxer/tools/pluginkit-archive-shim
```

That makes it call `huxerui_use_library(... TARGET HuxerUI::Archive PATH
...)` against this directory instead of fetching Lib-Archive. The project
is shaped like the other HuxerUI libraries (`HuxerUIProject.cmake` plan
JSON, `huxerui_add_library(huxerui_archive)`, alias `HuxerUI::Archive`,
PUBLIC include directory), so the library-graph integration treats it the
same way.

## Host tests

Fixtures are generated with python `zipfile`; the SDK headers compile on
the host as-is, and the shim only calls `File::Path()`, so the test binary
supplies that one member instead of linking the whole SDK:

```sh
python3 tests/make_fixtures.py /tmp/archive-shim-fixtures
g++ -std=c++20 -Wall -Wextra -Wpedantic \
    -I include -I "$HUXERUI_HOME/include" \
    src/archive_zip.cpp tests/archive_zip_tests.cpp -o /tmp/archive_zip_tests -lz
/tmp/archive_zip_tests /tmp/archive-shim-fixtures
```

Or through CMake with `-DHUXERUI_ARCHIVE_BUILD_TESTS=ON` (that build links
the real framework `File` through `huxerui_archive`).

Coverage: PluginKit-shaped open/read/extract, Stored/Deflate/empty/nested
entries, ZIP64, CRC corruption, unsupported method, non-ZIP/truncated/
missing files, every unsafe-path shape, symlink/fifo entries, duplicate and
file/dir-conflict tables, `max_entries`, cumulative and preflighted output
budgets, no-overwrite extraction, and symlinked destination parents.
