#include "../include/file_operations.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

size_t skip_bom(std::string_view s) {
  return s.starts_with(kUtf8Bom) ? kUtf8Bom.size() : 0;
}

bool is_ident_char(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

void skip_string(const std::string& s, size_t& i) {
  const char quote = s[i];
  const bool triple =
    i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
  i += triple ? 3 : 1;
  while (i < s.size()) {
    if (s[i] == '\\') {
      i += i + 1 < s.size() ? 2 : 1;
      continue;
    }
    if (triple) {
      if (i + 2 < s.size() && s[i] == quote && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        return;
      }
    } else if (s[i] == quote) {
      ++i;
      return;
    } else if (s[i] == '\n') {
      return;
    }
    ++i;
  }
}

// The pinned tree-sitter-python release does not parse PEP 810 lazy imports.
// Replace the lazy keyword in place to preserve byte offsets and lines.
void rewrite_lazy_imports(std::string& s) {
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = skip_bom(s); i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      statement_start = false;
      skip_string(s, i);
      continue;
    }
    if (c == '\n') {
      if (bracket_depth == 0) statement_start = true;
      ++i;
      continue;
    }
    if (c == '[' || c == '{' || c == '(') {
      ++bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if (c == ']' || c == '}' || c == ')') {
      if (bracket_depth > 0) --bracket_depth;
      statement_start = false;
      ++i;
      continue;
    }
    if ((c == ';' || c == ':') && bracket_depth == 0) {
      statement_start = true;
      ++i;
      continue;
    }
    if (c == '\\' && bracket_depth == 0) {
      size_t next = i + 1;
      if (next < s.size() && s[next] == '\r') ++next;
      if (next < s.size() && s[next] == '\n') {
        i = next + 1;
        continue;
      }
    }
    if ((c == ' ' || c == '\t' || c == '\r' || c == '\f') && statement_start) {
      ++i;
      continue;
    }
    if (!is_ident_char(static_cast<unsigned char>(c))) {
      statement_start = false;
      ++i;
      continue;
    }
    const size_t start = i;
    while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i]))) ++i;
    const std::string_view word(s.data() + start, i - start);
    if (statement_start && word == "lazy") {
      auto skip_hspace = [&](size_t p) {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
        return p;
      };
      size_t word_start = skip_hspace(i);
      bool separated = word_start != i;
      while (word_start < s.size() && s[word_start] == '\\') {
        size_t p = word_start + 1;
        if (p < s.size() && s[p] == '\r') ++p;
        if (p >= s.size() || s[p] != '\n') break;
        separated = true;
        word_start = skip_hspace(p + 1);
      }
      const size_t word_end = [&] {
        size_t p = word_start;
        while (p < s.size() && is_ident_char(static_cast<unsigned char>(s[p])))
          ++p;
        return p;
      }();
      const std::string_view next(s.data() + word_start, word_end - word_start);
      if (separated && (next == "import" || next == "from")) {
        s[start] = 'p';
        s[start + 1] = 'a';
        s[start + 2] = 's';
        s[start + 3] = 's';
        s[start + 4] = ';';
        i = start + 5;
        statement_start = false;
        continue;
      }
    }
    statement_start = false;
  }
}

std::string normalize_python_source(std::string source) {
  rewrite_lazy_imports(source);
  return source;
}

bool valid_utf8(std::string_view bytes) {
  size_t i = 0;
  while (i < bytes.size()) {
    const auto c = static_cast<unsigned char>(bytes[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t len = 0;
    uint32_t cp = 0u;
    const auto uc = static_cast<unsigned int>(c);
    if ((uc & 0xE0u) == 0xC0u) {
      len = 2;
      cp = uc & 0x1Fu;
    } else if ((uc & 0xF0u) == 0xE0u) {
      len = 3;
      cp = uc & 0x0Fu;
    } else if ((uc & 0xF8u) == 0xF0u) {
      len = 4;
      cp = uc & 0x07u;
    } else {
      return false;
    }
    if (i + len > bytes.size()) return false;
    for (size_t k = 1; k < len; ++k) {
      const auto cc = static_cast<unsigned char>(bytes[i + k]);
      const auto ucc = static_cast<unsigned int>(cc);
      if ((ucc & 0xC0u) != 0x80u) return false;
      cp = (cp << 6u) | (ucc & 0x3Fu);
    }
    if ((len == 2 && cp < 0x80u) || (len == 3 && cp < 0x800u) ||
        (len == 4 && cp < 0x10000u) || cp > 0x10FFFFu ||
        (cp >= 0xD800u && cp <= 0xDFFFu))
      return false;
    i += len;
  }
  return true;
}

enum class Codec : std::uint8_t { Utf8, Latin1, AsciiCompatible };

std::string normalize_codec_name(const std::string& raw) {
  std::string name;
  name.reserve(raw.size());
  for (unsigned char c : raw) {
    if (c >= 'A' && c <= 'Z')
      name.push_back(static_cast<char>(c - 'A' + 'a'));
    else if (c == '-' || c == ' ')
      name.push_back('_');
    else
      name.push_back(static_cast<char>(c));
  }
  return name;
}

bool equals_any(const std::string& name,
                std::initializer_list<std::string_view> names) {
  for (std::string_view candidate : names)
    if (name == candidate) return true;
  return false;
}

bool starts_with_any(const std::string& name,
                     std::initializer_list<std::string_view> prefixes) {
  for (std::string_view prefix : prefixes)
    if (name.starts_with(prefix)) return true;
  return false;
}

bool is_utf8_codec(const std::string& name) {
  return equals_any(name, {"utf_8", "utf8", "u8", "utf", "cp65001"}) ||
         name.starts_with("utf_8_");
}

bool is_latin1_codec(const std::string& name) {
  return equals_any(name, {"latin", "latin1", "latin_1", "l1", "iso_8859_1",
                           "iso8859", "iso8859_1", "8859", "cp819", "ibm819",
                           "iso_latin_1", "iso_ir_100", "csisolatin1"}) ||
         starts_with_any(name, {"latin_1_", "iso_8859_1_", "iso_latin_1_"});
}

bool is_ascii_compatible_codec(const std::string& name) {
  return equals_any(name, {"ascii", "us_ascii", "us"}) ||
         starts_with_any(name, {"cp125", "windows_125", "iso8859_", "iso_8859_",
                                "latin", "koi8_"});
}

Codec codec_named(const std::string& raw) {
  const std::string name = normalize_codec_name(raw);
  if (is_utf8_codec(name)) return Codec::Utf8;
  if (is_latin1_codec(name)) return Codec::Latin1;
  if (is_ascii_compatible_codec(name)) return Codec::AsciiCompatible;
  throw std::runtime_error("declares unsupported encoding: " + raw);
}

bool find_cookie(std::string_view line, std::string& out) {
  for (char c : line)
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  size_t p = 0;
  while (p < line.size() &&
         (line[p] == ' ' || line[p] == '\t' || line[p] == '\f'))
    ++p;
  if (p >= line.size() || line[p] != '#') return false;
  ++p;
  while (p < line.size()) {
    size_t pos = line.find("coding", p);
    if (pos == std::string_view::npos) return false;
    size_t q = pos + 6;
    if (q < line.size() && (line[q] == ':' || line[q] == '=')) {
      ++q;
      while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) ++q;
      const size_t start = q;
      while (q < line.size() &&
             ((line[q] >= 'a' && line[q] <= 'z') ||
              (line[q] >= 'A' && line[q] <= 'Z') ||
              (line[q] >= '0' && line[q] <= '9') || line[q] == '-' ||
              line[q] == '_' || line[q] == '.'))
        ++q;
      if (q > start) {
        out.assign(line.substr(start, q - start));
        return true;
      }
    }
    p = pos + 6;
  }
  return false;
}

bool blank_or_comment_line(std::string_view line) {
  size_t p = 0;
  while (p < line.size() &&
         (line[p] == ' ' || line[p] == '\t' || line[p] == '\f'))
    ++p;
  return p == line.size() || line[p] == '#' || line[p] == '\r';
}

Codec declared_codec(std::string_view body) {
  const size_t first_end = body.find('\n');
  const std::string_view first =
    first_end == std::string_view::npos ? body : body.substr(0, first_end);
  std::string cookie;
  if (find_cookie(first, cookie)) return codec_named(cookie);
  if (!blank_or_comment_line(first)) return Codec::Utf8;
  if (first_end == std::string_view::npos) return Codec::Utf8;
  const std::string_view rest = body.substr(first_end + 1);
  const size_t second_end = rest.find('\n');
  const std::string_view second =
    second_end == std::string_view::npos ? rest : rest.substr(0, second_end);
  if (find_cookie(second, cookie)) return codec_named(cookie);
  return Codec::Utf8;
}

std::string decode_python_source(const std::string& bytes) {
  const bool has_bom = std::string_view(bytes).starts_with(kUtf8Bom);
  const std::string_view body =
    has_bom ? std::string_view(bytes).substr(kUtf8Bom.size())
            : std::string_view(bytes);
  const Codec codec = declared_codec(body);
  if (has_bom && codec != Codec::Utf8)
    throw std::runtime_error("has a UTF-8 BOM but declares another encoding");
  if (codec == Codec::Utf8) {
    if (!valid_utf8(bytes))
      throw std::runtime_error(
        "is not valid UTF-8 and declares no other encoding");
    return bytes;
  }
  if (codec == Codec::Latin1) {
    std::string decoded;
    decoded.reserve(body.size() * 2);
    for (unsigned char c : body) {
      if (c < 0x80) {
        decoded.push_back(static_cast<char>(c));
      } else {
        const auto uc = static_cast<unsigned int>(c);
        decoded.push_back(static_cast<char>(0xC0u | (uc >> 6u)));
        decoded.push_back(static_cast<char>(0x80u | (uc & 0x3Fu)));
      }
    }
    return decoded;
  }
  bool ascii = true;
  for (unsigned char c : body)
    if (c >= 0x80) {
      ascii = false;
      break;
    }
  if (!ascii)
    throw std::runtime_error(
      "declares an encoding cognity decodes only for ASCII text");
  return std::string(body);
}

}  // namespace

std::string load_file_content(std::string& path) {
  std::ifstream file;
  std::stringstream buffer;

  file.open(path, std::ios::binary);
  if (file.fail()) {
    throw std::runtime_error("Failed to open file: " + path);
  }

  buffer << file.rdbuf();
  file.close();

  return buffer.str();
}

std::string decode_source(const std::string& bytes, Language lang) {
  if (lang == Language::Python)
    return normalize_python_source(decode_python_source(bytes));
  if (!valid_utf8(bytes)) throw std::runtime_error("is not valid UTF-8");
  const std::string_view view(bytes);
  if (view.starts_with(kUtf8Bom))
    return std::string(view.substr(kUtf8Bom.size()));
  return bytes;
}
