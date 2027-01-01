#ifndef FILE_OPERATIONS_H
#define FILE_OPERATIONS_H

#include <string>
#include <string_view>

#include "./gsg.h"

inline constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

std::string load_file_content(std::string&);

// Decoded source pair: `decoded` is the text in UTF-8 before grammar-only
// normalization; `normalized` is the parse-ready text used for analysis and
// plans. For Python the two strings have the same byte length and line
// boundaries because normalization rewrites bytes in place.
struct SourceDecoding {
  std::string decoded;
  std::string normalized;
};

// Decode source bytes for analysis. Python honors PEP 263 coding cookies and a
// UTF-8 BOM, and accepts the Python 3.15 syntax the pinned grammar lacks. Other
// languages require valid UTF-8. Throws std::runtime_error on failure.
std::string decode_source(const std::string& bytes, Language lang);

// Decode source bytes and keep both the unnormalized text and the parse-ready
// text. Both strings have the same byte length and line boundaries. Throws
// std::runtime_error on failure.
SourceDecoding decode_source_pair(const std::string& bytes, Language lang);

// Apply grammar-only normalization to text that is already decoded.
std::string normalize_decoded_source(const std::string& decoded, Language lang);

// Encode UTF-8 text into the encoding declared by `raw_reference`, preserving
// the raw file encoding for fix replacements. Python honors PEP 263 cookies and
// a UTF-8 BOM; other languages encode UTF-8 as-is. Throws std::runtime_error
// when the text cannot be represented in the declared encoding.
std::string encode_source_text(const std::string& utf8,
                               const std::string& raw_reference, Language lang);

#endif
