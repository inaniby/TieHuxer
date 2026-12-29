#pragma once

// Self-written SHA-256 (FIPS 180-4) for plugin payload digests and
// contract fingerprints (DESIGN §2 不变式 2 批准绑字节、§3 指纹三处验).
// No OpenSSL/BoringSSL dependency: the core stays host-testable and the
// Android manual pipeline gains no new linked library. Correctness is
// pinned by FIPS test vectors in tests/plugin_tests.cpp, not by
// comparing against this implementation's own output.

#include <cstddef>
#include <cstdint>
#include <string>

namespace tiehuxer::core::plugin {

class Sha256 {
 public:
  Sha256();
  void Update(const void* data, std::size_t size);
  void Update(const std::string& data) { Update(data.data(), data.size()); }
  // 64 lowercase hex chars. The object must not be reused afterwards.
  std::string FinalHex();

 private:
  void Compress(const std::uint8_t block[64]);
  std::uint32_t state_[8];
  std::uint64_t total_bytes_ = 0;
  std::uint8_t buffer_[64];
  std::size_t buffer_size_ = 0;
};

std::string Sha256Hex(const std::string& data);

}  // namespace tiehuxer::core::plugin
