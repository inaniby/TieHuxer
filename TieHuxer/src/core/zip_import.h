#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace tiehuxer::core {

/// Minimal self-written ZIP reader for importing original-host projects
/// (Lib-Archive has no LICENSE, so it must not be linked; see
/// research/LIB-MAPPING.md). Supports stored + deflate entries via zlib
/// inflate, rejects path traversal and encrypted/zip64 entries.
struct ZipImportResult {
  bool ok = false;
  int files = 0;
  std::string project_path;  // extracted project directory
  std::string error;
};

/// Extracts zip_path into <projects_dir>/<zip stem>/, stripping a single
/// shared top-level folder when present. Fails if the target exists.
ZipImportResult ImportProjectZip(const std::string& zip_path,
                                 const std::string& projects_dir);

/// One central-directory entry of a ZIP archive (绳包 .tlb inspection).
struct ZipEntryInfo {
  std::string name;
  std::uint64_t plain_size = 0;
  bool is_dir = false;
};

/// Lists archive entries without extracting. Same safety rules as the
/// importer: no traversal/backslash names, no encrypted/ZIP64/symlink
/// entries, no duplicate names, entry-count and total-size caps.
bool ListZipEntries(const std::string& zip_path,
                    std::vector<ZipEntryInfo>* entries, std::string* error);

/// Reads one entry's decompressed bytes (CRC verified). Fails when the
/// entry is absent.
bool ReadZipEntry(const std::string& zip_path, const std::string& entry_name,
                  std::string* content, std::string* error);

/// Extracts the whole archive into dest_dir, which must not exist yet
/// (created by this call; removed again on failure so a half-extracted
/// tree never masquerades as installed). Entry names are kept verbatim.
bool ExtractZipArchive(const std::string& zip_path,
                       const std::string& dest_dir, int* files,
                       std::string* error);

/// Writes entries (name -> bytes; names ending in '/' are directory
/// entries) as a stored ZIP with UTF-8 names, the same shape
/// ExportProjectZip produces and ListZipEntries reads back. Used by
/// 制作绳包 (.tlb = ZIP + root lib.json, UI-062). Overwrites zip_path;
/// parent directories are created. Entry names must be relative and
/// free of ".." segments.
bool WriteZipArchive(
    const std::string& zip_path,
    const std::vector<std::pair<std::string, std::string>>& entries,
    std::string* error);

struct ZipExportResult {
  bool ok = false;
  int files = 0;
  std::string zip_path;
  std::string error;
};

/// Writes project_path as a stored (uncompressed) ZIP at zip_path with
/// the project folder as the single top-level entry, so the result
/// round-trips through ImportProjectZip. Generated dirs (.cache, build)
/// are skipped. Overwrites an existing zip_path.
ZipExportResult ExportProjectZip(const std::string& project_path,
                                 const std::string& zip_path);

}  // namespace tiehuxer::core
