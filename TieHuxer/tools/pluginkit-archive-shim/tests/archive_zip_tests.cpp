// Host tests for the ZIP-only Archive shim.
//
// Fixtures are built by make_fixtures.py (python zipfile); this binary takes
// the fixture directory as argv[1] and creates scratch extraction trees
// under it. Exit code 0 means every check passed.
//
// On the host the SDK headers compile as-is, but linking the whole SDK just
// to resolve huxerui::File is unnecessary: the shim only calls File::Path(),
// so unless ARCHIVE_SHIM_TEST_USE_SDK_FILE is defined (the CMake test build,
// which links the framework through huxerui_archive) this file provides the
// two File members the shim and the tests use.

#include <huxerui/archive.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifndef ARCHIVE_SHIM_TEST_USE_SDK_FILE
namespace huxerui {
File::File(std::string_view path) : path_(path) {}
std::string File::Path() const { return path_; }
} // namespace huxerui
#endif

namespace {

namespace fs = std::filesystem;
using namespace huxerui::archive;

int g_checks = 0;
int g_failures = 0;
fs::path g_fixtures;

void Check(bool condition, const std::string& name) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::cout << "FAIL: " << name << '\n';
  }
}

template <class T>
void CheckError(const huxerui::Result<T, ArchiveError>& result, ArchiveErrorCode code,
                const std::string& name) {
  ++g_checks;
  if (result.Succeeded() || result.Error().code != code) {
    ++g_failures;
    std::cout << "FAIL: " << name << " (expected error " << static_cast<int>(code) << ", got "
              << (result.Succeeded() ? std::string("success")
                                     : std::to_string(static_cast<int>(result.Error().code)) + ": " +
                                           result.Error().message)
              << ")\n";
  }
}

huxerui::File Fixture(const std::string& name) { return huxerui::File((g_fixtures / name).string()); }

std::string AsText(const huxerui::Bytes& bytes) {
  return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

std::string ReadFileText(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

void ExpectOpenError(const std::string& fixture, ArchiveErrorCode code, const std::string& name) {
  CheckError(ArchiveReader::Open(Fixture(fixture)), code, name);
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: archive_zip_tests <fixture-dir>\n";
    return 2;
  }
  g_fixtures = fs::absolute(argv[1]);

  // --- PluginKit-shaped usage (mirrors package_bundle.cpp call shapes) ---
  {
    auto reader = ArchiveReader::Open(Fixture("basic.zip"), {.max_output_bytes = 64 * 1024});
    Check(reader.Succeeded(), "open basic.zip with designated-initializer options");
    if (reader.Succeeded()) {
      auto bytes = reader->ReadEntry("bundle.json");
      Check(bytes.Succeeded() && AsText(bytes.Value()) == "{\"schema_version\": 1}",
            "ReadEntry bundle.json (deflated)");
    }
    ArchiveReadOptions limits;
    limits.max_output_bytes *= 1; // ExtractBundleTargets scales the default budget
    auto extract_reader = ArchiveReader::Open(Fixture("basic.zip"), limits);
    Check(extract_reader.Succeeded(), "open basic.zip with default options");
    const fs::path staging = g_fixtures / "out-plugin-shape";
    fs::remove_all(staging);
    fs::create_directories(staging);
    const std::vector<std::string_view> paths{"targets/android-arm64"};
    auto extracted = extract_reader->ExtractEntries(paths, huxerui::File(staging.string()));
    Check(extracted.Succeeded(), "ExtractEntries targets/android-arm64");
    const std::string payload = ReadFileText(staging / "targets" / "android-arm64");
    Check(payload.size() == 5004 && payload.compare(0, 4, "\x7f" "ELF") == 0,
          "extracted target preserves relative path and contents");
  }

  {
    // Regression 2026-12-24: real .hpk extraction asks for the target
    // directory without trailing slash and expects the whole subtree.
    auto reader = ArchiveReader::Open(Fixture("hpk.zip"));
    Check(reader.Succeeded(), "open hpk.zip");
    const fs::path staging = g_fixtures / "out-hpk";
    fs::remove_all(staging);
    fs::create_directories(staging);
    const std::vector<std::string_view> paths{"targets/android-arm64-v8a"};
    auto extracted = reader->ExtractEntries(paths, huxerui::File(staging.string()));
    Check(extracted.Succeeded(), "ExtractEntries target directory subtree");
    Check(ReadFileText(staging / "targets" / "android-arm64-v8a" / "plugin.json") ==
              "{\"id\": \"x\"}",
          "extracted plugin.json from subtree");
    Check(fs::file_size(staging / "targets" / "android-arm64-v8a" / "plugin.so") == 2004,
          "extracted plugin.so from subtree");
  }

  // --- ReadEntry basics ---
  {
    auto reader = ArchiveReader::Open(Fixture("basic.zip"));
    Check(reader.Succeeded(), "open basic.zip");
    auto stored = reader->ReadEntry("readme.txt");
    Check(stored.Succeeded() && AsText(stored.Value()) == "stored text\n", "ReadEntry stored");
    auto empty = reader->ReadEntry("empty.bin");
    Check(empty.Succeeded() && empty.Value().empty(), "ReadEntry empty deflated");
    auto nested = reader->ReadEntry("deep/nested/dir/file.txt");
    Check(nested.Succeeded() && AsText(nested.Value()) == "nested\n", "ReadEntry nested");
    CheckError(reader->ReadEntry("missing.txt"), ArchiveErrorCode::NotFound, "ReadEntry missing");
    CheckError(reader->ReadEntry("targets/"), ArchiveErrorCode::InvalidArchive,
               "ReadEntry directory entry");
    CheckError(reader->ReadEntry("../etc/passwd"), ArchiveErrorCode::NotFound,
               "ReadEntry traversal is simply not found");
  }
  {
    auto reader = ArchiveReader::Open(Fixture("zip64.zip"));
    Check(reader.Succeeded(), "open zip64.zip");
    auto data = reader->ReadEntry("big-ish.bin");
    Check(data.Succeeded() && data.Value().size() == 100000, "ReadEntry ZIP64 entry");
  }
  {
    auto reader = ArchiveReader::Open(Fixture("empty.zip"));
    Check(reader.Succeeded(), "open empty.zip");
    CheckError(reader->ReadEntry("x"), ArchiveErrorCode::NotFound, "empty archive has no entries");
  }
  if (fs::exists(g_fixtures / "bzip2.zip")) {
    auto reader = ArchiveReader::Open(Fixture("bzip2.zip"));
    Check(reader.Succeeded(), "open bzip2.zip (method checked on use)");
    CheckError(reader->ReadEntry("data.txt"), ArchiveErrorCode::Unsupported,
               "ReadEntry bzip2 method unsupported");
  }
  {
    auto reader = ArchiveReader::Open(Fixture("crc.zip"));
    Check(reader.Succeeded(), "open crc.zip");
    CheckError(reader->ReadEntry("data.txt"), ArchiveErrorCode::InvalidArchive,
               "ReadEntry CRC mismatch");
  }
  ExpectOpenError("notzip.bin", ArchiveErrorCode::InvalidArchive, "open non-ZIP");
  ExpectOpenError("truncated.zip", ArchiveErrorCode::InvalidArchive, "open truncated ZIP");
  ExpectOpenError("does-not-exist.zip", ArchiveErrorCode::Io, "open missing file is Io");

  // --- Path safety / duplicates at Open ---
  ExpectOpenError("duplicate.zip", ArchiveErrorCode::DuplicateEntry, "duplicate paths rejected");
  ExpectOpenError("file-dir-conflict.zip", ArchiveErrorCode::DuplicateEntry,
                  "file/directory conflict rejected");
  ExpectOpenError("unsafe-dotdot.zip", ArchiveErrorCode::UnsafePath, ".. rejected");
  ExpectOpenError("unsafe-nested-dotdot.zip", ArchiveErrorCode::UnsafePath, "nested .. rejected");
  ExpectOpenError("unsafe-absolute.zip", ArchiveErrorCode::UnsafePath, "absolute rejected");
  ExpectOpenError("unsafe-backslash.zip", ArchiveErrorCode::UnsafePath, "backslash rejected");
  ExpectOpenError("unsafe-drive.zip", ArchiveErrorCode::UnsafePath, "drive-absolute rejected");
  ExpectOpenError("unsafe-dot-segment.zip", ArchiveErrorCode::UnsafePath, ". segment rejected");
  ExpectOpenError("unsafe-empty-segment.zip", ArchiveErrorCode::UnsafePath, "empty segment rejected");
  ExpectOpenError("symlink.zip", ArchiveErrorCode::UnsafePath, "symlink entry rejected");
  ExpectOpenError("fifo.zip", ArchiveErrorCode::UnsafePath, "fifo entry rejected");

  // --- Limits ---
  {
    ArchiveReadOptions options;
    options.max_entries = 10;
    CheckError(ArchiveReader::Open(Fixture("many.zip"), options), ArchiveErrorCode::LimitExceeded,
               "max_entries exceeded");
    options.max_entries = 20;
    Check(ArchiveReader::Open(Fixture("many.zip"), options).Succeeded(), "max_entries exact fit");
  }
  {
    // Cumulative output budget across reads through one reader.
    ArchiveReadOptions options;
    options.max_output_bytes = 2500;
    auto reader = ArchiveReader::Open(Fixture("budget.zip"), options);
    Check(reader.Succeeded(), "open budget.zip");
    Check(reader->ReadEntry("a.bin").Succeeded(), "budget: first 1000 bytes");
    Check(reader->ReadEntry("b.bin").Succeeded(), "budget: second 1000 bytes");
    CheckError(reader->ReadEntry("c.bin"), ArchiveErrorCode::LimitExceeded,
               "budget: third read exceeds cumulative limit");
  }
  {
    ArchiveReadOptions options;
    options.max_output_bytes = 999;
    auto reader = ArchiveReader::Open(Fixture("budget.zip"), options);
    CheckError(reader->ReadEntry("a.bin"), ArchiveErrorCode::LimitExceeded,
               "budget: single entry larger than budget");
  }

  // --- ExtractEntries ---
  {
    auto reader = ArchiveReader::Open(Fixture("basic.zip"));
    const fs::path dest = g_fixtures / "out-basic";
    fs::remove_all(dest); // destination need not exist yet
    const std::vector<std::string_view> paths{"readme.txt", "deep/nested/dir/file.txt", "targets/"};
    auto extracted = reader->ExtractEntries(paths, huxerui::File(dest.string()));
    Check(extracted.Succeeded(), "ExtractEntries creates destination and directories");
    Check(ReadFileText(dest / "readme.txt") == "stored text\n", "extracted readme contents");
    Check(ReadFileText(dest / "deep" / "nested" / "dir" / "file.txt") == "nested\n",
          "extracted nested contents");
    Check(fs::is_directory(dest / "targets"), "extracted directory entry");

    // Never overwrite: second extraction of the same file must fail and
    // leave the existing file untouched.
    const std::vector<std::string_view> again{"readme.txt"};
    CheckError(reader->ExtractEntries(again, huxerui::File(dest.string())),
               ArchiveErrorCode::AlreadyExists, "ExtractEntries refuses to overwrite");
    Check(ReadFileText(dest / "readme.txt") == "stored text\n", "existing file untouched");

    const std::vector<std::string_view> missing{"nope.txt"};
    CheckError(reader->ExtractEntries(missing, huxerui::File(dest.string())),
               ArchiveErrorCode::NotFound, "ExtractEntries missing entry");
    const std::vector<std::string_view> twice{"empty.bin", "empty.bin"};
    CheckError(reader->ExtractEntries(twice, huxerui::File(dest.string())),
               ArchiveErrorCode::DuplicateEntry, "ExtractEntries duplicate request");
    const std::vector<std::string_view> none;
    Check(reader->ExtractEntries(none, huxerui::File(dest.string())).Succeeded(),
          "ExtractEntries empty request is a no-op");
  }
  {
    // Budget is preflighted: nothing is written when the total exceeds it.
    ArchiveReadOptions options;
    options.max_output_bytes = 1500;
    auto reader = ArchiveReader::Open(Fixture("budget.zip"), options);
    const fs::path dest = g_fixtures / "out-budget";
    fs::remove_all(dest);
    const std::vector<std::string_view> paths{"a.bin", "b.bin"};
    CheckError(reader->ExtractEntries(paths, huxerui::File(dest.string())),
               ArchiveErrorCode::LimitExceeded, "ExtractEntries budget preflight");
    Check(!fs::exists(dest / "a.bin") && !fs::exists(dest / "b.bin"),
          "budget failure writes nothing");
    const std::vector<std::string_view> one{"a.bin"};
    Check(reader->ExtractEntries(one, huxerui::File(dest.string())).Succeeded(),
          "ExtractEntries within budget");
    Check(fs::file_size(dest / "a.bin") == 1000, "extracted a.bin size");
  }
  {
    // A symlink planted in the destination tree blocks extraction through it.
    auto reader = ArchiveReader::Open(Fixture("basic.zip"));
    const fs::path dest = g_fixtures / "out-symlink";
    const fs::path outside = g_fixtures / "out-symlink-target";
    fs::remove_all(dest);
    fs::remove_all(outside);
    fs::create_directories(dest);
    fs::create_directories(outside);
    std::error_code ec;
    fs::create_directory_symlink(outside, dest / "deep", ec);
    Check(!ec, "plant destination symlink");
    const std::vector<std::string_view> paths{"deep/nested/dir/file.txt"};
    CheckError(reader->ExtractEntries(paths, huxerui::File(dest.string())),
               ArchiveErrorCode::UnsafePath, "ExtractEntries refuses symlinked parent");
    Check(!fs::exists(outside / "nested"), "nothing written through the symlink");
  }

  std::cout << (g_failures == 0 ? "PASS" : "FAIL") << ": " << (g_checks - g_failures) << "/"
            << g_checks << " checks passed\n";
  return g_failures == 0 ? 0 : 1;
}
