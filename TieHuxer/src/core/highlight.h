#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace tiehuxer::core {

enum class TokenKind {
  Plain,
  Keyword,
  TypeName,
  String,
  Number,
  Comment,
  Annotation,
};

/// Byte-offset span over UTF-8 source.
struct TokenSpan {
  std::size_t start = 0;
  std::size_t end = 0;
  TokenKind kind = TokenKind::Plain;
  bool operator==(const TokenSpan&) const = default;
};

/// Tokenizes .t (结绳) source for editor highlighting. Covers keywords,
/// [[...]] long strings, "..." strings, // and /* */ comments, numbers and
/// @annotations. Spans are non-overlapping and sorted; gaps are Plain.
std::vector<TokenSpan> HighlightTieSource(const std::string& source);

bool IsTieKeyword(const std::string& word);

/// Identity fingerprint of an editor document, sampled from a few
/// lines so it stays O(sample) on huge files. The decoration
/// provider outlives editor sessions, and a fresh session restarts
/// its document_generation/text_revision counters -- so generation
/// + revision alone cannot tell "same document" from "different
/// document, coincidentally equal counters" (2026-12-19 video:
/// opening a second project painted the previous project's spans).
struct DocumentFingerprint {
  std::size_t line_count = 0;
  std::size_t byte_length = 0;
  std::size_t sample_hash = 0;
  bool operator==(const DocumentFingerprint&) const = default;
};

/// Hashes the sampled lines (first, thirds, last) with their line
/// indices. `sampled_lines` are the texts at those indices, in
/// order; duplicates are fine for short documents.
DocumentFingerprint FingerprintDocument(
    std::size_t line_count, std::size_t byte_length,
    const std::vector<std::string>& sampled_lines);

}  // namespace tiehuxer::core
