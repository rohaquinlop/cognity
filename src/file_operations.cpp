#include "../include/file_operations.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

bool is_ident_char(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

void skip_string(const std::string& s, size_t& i) {
  const char quote = s[i];
  bool triple = i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
  i += triple ? 3 : 1;
  while (i < s.size()) {
    if (s[i] == '\\') {
      i += i + 1 < s.size() ? 2 : 1;
      continue;
    }
    if (triple) {
      if (s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        return;
      }
      ++i;
      continue;
    }
    if (s[i] == quote) {
      ++i;
      return;
    }
    if (s[i] == '\n') return;
    ++i;
  }
}

// PEP 798 unpacking in comprehension bodies is valid Python 3.15 syntax that
// the pinned tree-sitter grammar does not parse. Blank only the leading splat
// of a comprehension body, preserving every byte offset and line.
void blank_comprehension_splats(std::string& s) {
  struct Frame {
    bool awaiting_body{true};
    bool has_star{false};
    size_t star_pos{0};
    size_t star_len{0};
    bool saw_for{false};
  };
  std::vector<Frame> stack;
  for (size_t i = 0; i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '\'' || c == '"') {
      if (!stack.empty()) stack.back().awaiting_body = false;
      skip_string(s, i);
      continue;
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      const size_t start = i;
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      if (!stack.empty()) {
        stack.back().awaiting_body = false;
        if (std::string_view(s).substr(start, i - start) == "for")
          stack.back().saw_for = true;
      }
      continue;
    }
    if (c == '[' || c == '{' || c == '(') {
      if (!stack.empty()) stack.back().awaiting_body = false;
      stack.push_back(Frame{});
      ++i;
      continue;
    }
    if (c == ']' || c == '}' || c == ')') {
      if (!stack.empty()) {
        Frame frame = stack.back();
        stack.pop_back();
        if (frame.has_star && frame.saw_for)
          for (size_t k = 0; k < frame.star_len; ++k)
            s[frame.star_pos + k] = ' ';
      }
      ++i;
      continue;
    }
    if (c == '*' && !stack.empty() && stack.back().awaiting_body) {
      Frame& frame = stack.back();
      const size_t len = (i + 1 < s.size() && s[i + 1] == '*') ? 2 : 1;
      frame.has_star = true;
      frame.star_pos = i;
      frame.star_len = len;
      frame.awaiting_body = false;
      i += len;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
      ++i;
      continue;
    }
    if (!stack.empty()) stack.back().awaiting_body = false;
    ++i;
  }
}

// PEP 810 lazy imports are valid Python 3.15 syntax that the pinned
// tree-sitter grammar does not parse. Rewrite the statement keyword in place
// as `pass;` with the same byte length, so no complexity or line moves.
void rewrite_lazy_imports(std::string& s) {
  bool statement_start = true;
  int bracket_depth = 0;
  for (size_t i = 0; i < s.size();) {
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
    if (c == ';' && bracket_depth == 0) {
      statement_start = true;
      ++i;
      continue;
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
    if (statement_start && word == "lazy" && i + 1 < s.size() &&
        (s[i] == ' ' || s[i] == '\t')) {
      size_t word_start = i + 1;
      while (word_start < s.size() &&
             (s[word_start] == ' ' || s[word_start] == '\t'))
        ++word_start;
      const size_t word_end = [&] {
        size_t p = word_start;
        while (p < s.size() && is_ident_char(static_cast<unsigned char>(s[p])))
          ++p;
        return p;
      }();
      const std::string_view next(s.data() + word_start, word_end - word_start);
      if (next == "import" || next == "from") {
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
  blank_comprehension_splats(source);
  rewrite_lazy_imports(source);
  return source;
}

bool valid_utf8(std::string_view bytes) {
  size_t i = 0;
  while (i < bytes.size()) {
    const unsigned char c = static_cast<unsigned char>(bytes[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t len = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) {
      len = 2;
      cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
      len = 3;
      cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
      len = 4;
      cp = c & 0x07;
    } else {
      return false;
    }
    if (i + len > bytes.size()) return false;
    for (size_t k = 1; k < len; ++k) {
      const unsigned char cc = static_cast<unsigned char>(bytes[i + k]);
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
        (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
      return false;
    i += len;
  }
  return true;
}

enum class Codec { Utf8, Latin1, AsciiCompatible };

std::string lower_ascii(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}

std::string normalize_codec_name(std::string name) {
  name = lower_ascii(std::move(name));
  for (char& c : name)
    if (c == '-' || c == ' ') c = '_';
  return name;
}

Codec codec_named(const std::string& raw) {
  const std::string name = normalize_codec_name(raw);
  static constexpr std::string_view kUtf8[] = {"utf_8", "utf8", "u8", "utf",
                                               "cp65001"};
  for (std::string_view n : kUtf8)
    if (name == n) return Codec::Utf8;
  if (name.rfind("utf_8_", 0) == 0) return Codec::Utf8;

  static constexpr std::string_view kLatin1[] = {
    "latin_1",   "latin1", "latin", "l1",         "iso_8859_1",
    "iso8859_1", "8859",   "cp819", "iso_latin_1"};
  for (std::string_view n : kLatin1)
    if (name == n) return Codec::Latin1;
  if (name.rfind("latin_1_", 0) == 0 || name.rfind("iso_8859_1_", 0) == 0 ||
      name.rfind("iso_latin_1_", 0) == 0)
    return Codec::Latin1;

  static constexpr std::string_view kAscii[] = {
    "ascii",       "us_ascii",   "646",        "us",          "mac_roman",
    "macroman",    "macintosh",  "mac_latin2", "maclatin2",   "mac_cyrillic",
    "maccyrillic", "mac_greek",  "macgreek",   "mac_iceland", "maciceland",
    "mac_turkish", "macturkish", "euc_jp",     "eucjp",       "euc_kr",
    "euckr",       "gbk",        "gb2312",     "gb18030",     "big5",
    "big5hkscs",   "shift_jis",  "shiftjis",   "sjis",        "cp932",
    "cp936",       "cp949",      "cp950"};
  for (std::string_view n : kAscii)
    if (name == n) return Codec::AsciiCompatible;
  static constexpr std::string_view kPrefixes[] = {
    "cp125", "windows_125", "iso8859_", "iso_8859_", "latin", "koi8_"};
  for (std::string_view p : kPrefixes)
    if (name.rfind(p, 0) == 0) return Codec::AsciiCompatible;

  throw std::runtime_error("declares the '" + name +
                           "' encoding, which cognity cannot decode");
}

bool find_cookie(std::string_view line, std::string& out) {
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
  const bool has_bom = bytes.rfind(std::string(kUtf8Bom), 0) == 0;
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
        decoded.push_back(static_cast<char>(0xC0 | (c >> 6)));
        decoded.push_back(static_cast<char>(0x80 | (c & 0x3F)));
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
  return bytes;
}
