#pragma once

// ZIP-only archive reader, written from scratch for TieHuxer's PluginKit
// integration. It provides exactly the API surface Lib-PluginKit's
// package_bundle.cpp uses from <huxerui/archive.h>, so PluginKit can be
// pointed at this directory (HPK_ARCHIVE_SOURCE_DIR) instead of Lib-Archive,
// whose own code carries no LICENSE and therefore must not be linked or
// copied. Only ZIP (Stored / Deflate) is supported; TAR, gzip, zstd, 7z and
// friends report ArchiveErrorCode::Unsupported or InvalidArchive.
//
// The archive is read through the local filesystem path behind huxerui::File
// (File::Path()); provider-backed entries without a local path and the Web
// virtual file system are not supported by this shim.

#include <huxerui/data.h>
#include <huxerui/file.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace huxerui::archive {

/// Portable failure categories for archive reading and extraction.
enum class ArchiveErrorCode {
  /// The bytes are not a well-formed ZIP archive (bad signatures, truncated
  /// structures, size or CRC mismatches, ...).
  InvalidArchive,
  /// A well-formed archive uses a feature this reader does not implement
  /// (compression method other than Stored/Deflate, encryption, multi-disk).
  Unsupported,
  /// The requested entry path is not present in the archive.
  NotFound,
  /// An entry path is absolute, escapes the destination, or names a link or
  /// other non-regular entry that must never be materialized.
  UnsafePath,
  /// The archive (or an extraction request) contains the same path twice, or
  /// a file where another entry needs a directory.
  DuplicateEntry,
  /// A limit from ArchiveReadOptions would be exceeded.
  LimitExceeded,
  /// The destination already contains an entry extraction would create.
  AlreadyExists,
  /// An underlying file-system operation failed.
  Io,
};

/// An operational failure with a portable category and a diagnostic message.
struct ArchiveError {
  ArchiveErrorCode code;
  std::string message;

  bool operator==(const ArchiveError&) const = default;
};

/// Limits applied by ArchiveReader.
///
/// max_entries bounds the number of central-directory entries accepted by
/// Open(). max_output_bytes is a cumulative budget for uncompressed bytes
/// produced through one reader: every successful ReadEntry() and every file
/// written by ExtractEntries() charges its uncompressed size against the
/// budget, and an operation whose declared output would exceed the remaining
/// budget fails with LimitExceeded before decompressing or writing anything.
/// The default budget is sized for one plugin-bundle target; callers
/// extracting several targets scale it by the target count.
struct ArchiveReadOptions {
  std::size_t max_entries = 100000;
  std::uint64_t max_output_bytes = std::uint64_t{1} << 30; // 1 GiB
};

/// A parsed ZIP central directory plus the limits it was opened with.
///
/// Open() validates every entry path (relative, no "..", ".", empty, NUL or
/// backslash segments, no duplicates, no symbolic links or other
/// non-regular entries) before returning, so ReadEntry() and
/// ExtractEntries() never have to re-check archive-controlled paths.
/// Entry data is read from the archive file on demand; the file must stay
/// in place and unchanged while the reader is in use.
///
/// A reader is not thread-safe: the output budget is mutable state, so
/// serialize calls on one reader (or open one reader per thread).
class ArchiveReader final {
public:
  /// Parses and validates the central directory of the ZIP archive at `file`.
  /// @return The reader, or an ArchiveError: Io when the file cannot be
  /// read, InvalidArchive when it is not a well-formed ZIP, UnsafePath /
  /// DuplicateEntry for hostile entry tables, LimitExceeded when the entry
  /// count exceeds options.max_entries.
  static Result<ArchiveReader, ArchiveError> Open(const File& file, ArchiveReadOptions options = {});

  /// Decompresses one regular-file entry, verifying its CRC-32.
  /// @param path Exact entry path as stored in the archive (forward slashes).
  /// @return The entry bytes, or NotFound / Unsupported / InvalidArchive /
  /// LimitExceeded as applicable.
  Result<Bytes, ArchiveError> ReadEntry(std::string_view path) const;

  /// Extracts the named entries below `destination`, preserving their
  /// relative paths and creating intermediate directories.
  ///
  /// All requested entries are validated before anything is written: every
  /// path must exist, appear once, fit the remaining output budget, and not
  /// collide with an existing destination entry (extraction never
  /// overwrites). Directory entries create directories; an already existing
  /// directory is accepted, an existing file or link is not. Intermediate
  /// destination components that already exist must be real directories, not
  /// symbolic links. Entry permissions from the archive are not applied;
  /// files are created with default permissions. A failure part-way through
  /// writing leaves already-written entries in place (no rollback).
  Result<void, ArchiveError> ExtractEntries(std::span<const std::string_view> paths,
                                            const File& destination) const;

private:
  struct Entry {
    std::string path; // As stored; directory entries keep the trailing '/'.
    bool is_directory = false;
    std::uint16_t method = 0;
    std::uint16_t flags = 0;
    std::uint32_t crc32 = 0;
    std::uint64_t compressed_size = 0;
    std::uint64_t uncompressed_size = 0;
    std::uint64_t local_header_offset = 0;
  };

  ArchiveReader(std::string archive_path, ArchiveReadOptions options, std::vector<Entry> entries,
                std::uint64_t central_directory_offset);

  const Entry* FindEntry(std::string_view path) const;
  Result<Bytes, ArchiveError> ReadEntryData(const Entry& entry) const;

  std::string archive_path_;
  ArchiveReadOptions options_;
  std::vector<Entry> entries_;
  std::uint64_t central_directory_offset_ = 0;
  mutable std::uint64_t output_bytes_used_ = 0;
};

} // namespace huxerui::archive
