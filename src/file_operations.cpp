#include "../include/file_operations.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
  for (size_t i = skip_bom(s); i < s.size();) {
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
    if (statement_start && word == "lazy" && i + 1 < s.size() &&
        (s[i] == ' ' || s[i] == '\t')) {
      size_t word_start = i + 1;
      auto skip_hspace = [&](size_t p) {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
        return p;
      };
      word_start = skip_hspace(word_start);
      if (word_start < s.size() && s[word_start] == '\\') {
        size_t p = word_start + 1;
        if (p < s.size() && s[p] == '\r') ++p;
        if (p < s.size() && s[p] == '\n') word_start = skip_hspace(p + 1);
      }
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

// Python 3.14 template strings (t"...") are valid syntax the pinned grammar
// lacks. Rewrite the t prefix to f in place, preserving byte offsets, so the
// interpolation expressions parse and score as f-string expressions.
void rewrite_template_strings(std::string& s) {
  const size_t bom = skip_bom(s);
  for (size_t i = bom; i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      continue;
    }
    if (c != '\'' && c != '"') {
      ++i;
      continue;
    }
    size_t start = i;
    while (start > bom) {
      const char p = s[start - 1];
      if (p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' ||
          p == 'U' || p == 'f' || p == 'F' || p == 't' || p == 'T')
        --start;
      else
        break;
    }
    const bool boundary =
      start == bom || !is_ident_char(static_cast<unsigned char>(s[start - 1]));
    bool has_t = false;
    bool has_f = false;
    if (boundary)
      for (size_t k = start; k < i; ++k) {
        has_t = has_t || s[k] == 't' || s[k] == 'T';
        has_f = has_f || s[k] == 'f' || s[k] == 'F';
      }
    if (!boundary || (!has_t && !has_f)) {
      skip_string(s, i);
      continue;
    }
    if (has_t && !has_f) {
      for (size_t k = start; k < i; ++k)
        if (s[k] == 't')
          s[k] = 'f';
        else if (s[k] == 'T')
          s[k] = 'F';
    }
    const char quote = c;
    const bool triple =
      i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
    i += triple ? 3 : 1;
    while (i < s.size()) {
      if (s[i] == '\\') {
        i += i + 1 < s.size() ? 2 : 1;
        continue;
      }
      if (s[i] == '{' && !(i + 1 < s.size() && s[i + 1] == '{')) {
        const size_t expr_start = i + 1;
        size_t j = expr_start;
        int depth = 1;
        while (j < s.size() && depth > 0) {
          if (s[j] == '\'' || s[j] == '"') {
            skip_string(s, j);
            continue;
          }
          if (s[j] == '{') ++depth;
          if (s[j] == '}') --depth;
          if (depth == 0) break;
          ++j;
        }
        if (depth == 0) {
          std::string expr = s.substr(expr_start, j - expr_start);
          rewrite_template_strings(expr);
          s.replace(expr_start, j - expr_start, expr);
          i = j + 1;
          continue;
        }
      }
      if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '{') {
        i += 2;
        continue;
      }
      if (s[i] == '}' && i + 1 < s.size() && s[i + 1] == '}') {
        i += 2;
        continue;
      }
      if (!triple && s[i] == quote) {
        ++i;
        break;
      }
      if (triple && s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        break;
      }
      ++i;
    }
  }
}

void blank_fstring_splats(std::string& s) {
  const size_t bom = skip_bom(s);
  for (size_t i = bom; i < s.size();) {
    const char c = s[i];
    if (c == '#') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (is_ident_char(static_cast<unsigned char>(c))) {
      while (i < s.size() && is_ident_char(static_cast<unsigned char>(s[i])))
        ++i;
      continue;
    }
    if (c != '\'' && c != '"') {
      ++i;
      continue;
    }
    size_t start = i;
    while (start > bom) {
      const char p = s[start - 1];
      if (p == 'r' || p == 'R' || p == 'b' || p == 'B' || p == 'u' ||
          p == 'U' || p == 'f' || p == 'F' || p == 't' || p == 'T')
        --start;
      else
        break;
    }
    const bool boundary =
      start == bom || !is_ident_char(static_cast<unsigned char>(s[start - 1]));
    bool is_f = false;
    if (boundary)
      for (size_t k = start; k < i; ++k)
        is_f = is_f || s[k] == 'f' || s[k] == 'F';
    if (!is_f) {
      skip_string(s, i);
      continue;
    }
    const char quote = c;
    const bool triple =
      i + 2 < s.size() && s[i + 1] == quote && s[i + 2] == quote;
    i += triple ? 3 : 1;
    while (i < s.size()) {
      if (s[i] == '\\') {
        i += i + 1 < s.size() ? 2 : 1;
        continue;
      }
      if (s[i] == '{' && !(i + 1 < s.size() && s[i + 1] == '{')) {
        const size_t expr_start = i + 1;
        size_t j = expr_start;
        int depth = 1;
        while (j < s.size() && depth > 0) {
          if (s[j] == '\'' || s[j] == '"') {
            skip_string(s, j);
            continue;
          }
          if (s[j] == '{') ++depth;
          if (s[j] == '}') --depth;
          if (depth == 0) break;
          ++j;
        }
        if (depth == 0) {
          std::string expr = s.substr(expr_start, j - expr_start);
          blank_fstring_splats(expr);
          blank_comprehension_splats(expr);
          s.replace(expr_start, j - expr_start, expr);
          i = j + 1;
          continue;
        }
      }
      if (s[i] == '{' && i + 1 < s.size() && s[i + 1] == '{') {
        i += 2;
        continue;
      }
      if (s[i] == '}' && i + 1 < s.size() && s[i + 1] == '}') {
        i += 2;
        continue;
      }
      if (!triple && s[i] == quote) {
        ++i;
        break;
      }
      if (triple && s[i] == quote && i + 2 < s.size() && s[i + 1] == quote &&
          s[i + 2] == quote) {
        i += 3;
        break;
      }
      ++i;
    }
  }
}

std::string normalize_python_source(std::string source) {
  rewrite_template_strings(source);
  blank_fstring_splats(source);
  blank_comprehension_splats(source);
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
  constexpr std::array<std::string_view, 6> kUtf8 = {
    "utf_8", "utf8", "u8", "utf", "cp65001", "utf_8_sig"};
  for (std::string_view n : kUtf8)
    if (name == n) return Codec::Utf8;

  constexpr std::array<std::string_view, 13> kLatin1Aliases = {
    "8859",      "cp819",      "csisolatin1",     "ibm819",     "iso8859",
    "iso8859_1", "iso_8859_1", "iso_8859_1_1987", "iso_ir_100", "l1",
    "latin",     "latin1",     "latin_1",
  };
  for (std::string_view n : kLatin1Aliases)
    if (name == n) return Codec::Latin1;

  constexpr std::array<std::string_view, 206> kAsciiAliases = {
    "1250",
    "1251",
    "1252",
    "1253",
    "1254",
    "1255",
    "1256",
    "1257",
    "1258",
    "646",
    "932",
    "936",
    "949",
    "950",
    "ansi_x3.4_1968",
    "ansi_x3.4_1986",
    "ansi_x3_4_1968",
    "arabic",
    "ascii",
    "asmo_708",
    "big5",
    "big5_hkscs",
    "big5_tw",
    "big5hkscs",
    "chinese",
    "cp1250",
    "cp1251",
    "cp1252",
    "cp1253",
    "cp1254",
    "cp1255",
    "cp1256",
    "cp1257",
    "cp1258",
    "cp367",
    "cp932",
    "cp936",
    "cp949",
    "cp950",
    "csascii",
    "csbig5",
    "cseuckr",
    "csiso58gb231280",
    "csisolatin2",
    "csisolatin3",
    "csisolatin4",
    "csisolatin5",
    "csisolatin6",
    "csisolatinarabic",
    "csisolatincyrillic",
    "csisolatingreek",
    "csisolatinhebrew",
    "cskoi8r",
    "csshiftjis",
    "cyrillic",
    "ecma_114",
    "ecma_118",
    "elot_928",
    "euc_cn",
    "euc_jp",
    "euc_kr",
    "euccn",
    "eucgb2312_cn",
    "eucjp",
    "euckr",
    "gb18030",
    "gb18030_2000",
    "gb2312",
    "gb2312_1980",
    "gb2312_80",
    "gbk",
    "greek",
    "greek8",
    "hebrew",
    "hkscs",
    "ibm367",
    "iso646_us",
    "iso8859_10",
    "iso8859_11",
    "iso8859_13",
    "iso8859_14",
    "iso8859_15",
    "iso8859_16",
    "iso8859_2",
    "iso8859_3",
    "iso8859_4",
    "iso8859_5",
    "iso8859_6",
    "iso8859_7",
    "iso8859_8",
    "iso8859_9",
    "iso_646.irv_1991",
    "iso_8859_10",
    "iso_8859_10_1992",
    "iso_8859_11",
    "iso_8859_11_2001",
    "iso_8859_13",
    "iso_8859_14",
    "iso_8859_14_1998",
    "iso_8859_15",
    "iso_8859_16",
    "iso_8859_16_2001",
    "iso_8859_2",
    "iso_8859_2_1987",
    "iso_8859_3",
    "iso_8859_3_1988",
    "iso_8859_4",
    "iso_8859_4_1988",
    "iso_8859_5",
    "iso_8859_5_1988",
    "iso_8859_6",
    "iso_8859_6_1987",
    "iso_8859_7",
    "iso_8859_7_1987",
    "iso_8859_8",
    "iso_8859_8_1988",
    "iso_8859_8_e",
    "iso_8859_8_i",
    "iso_8859_9",
    "iso_8859_9_1989",
    "iso_celtic",
    "iso_ir_101",
    "iso_ir_109",
    "iso_ir_110",
    "iso_ir_126",
    "iso_ir_127",
    "iso_ir_138",
    "iso_ir_144",
    "iso_ir_148",
    "iso_ir_157",
    "iso_ir_199",
    "iso_ir_226",
    "iso_ir_58",
    "iso_ir_6",
    "koi8_r",
    "koi8_t",
    "koi8_u",
    "korean",
    "ks_c_5601",
    "ks_c_5601_1987",
    "ks_x_1001",
    "ksc5601",
    "ksx1001",
    "l10",
    "l2",
    "l3",
    "l4",
    "l5",
    "l6",
    "l7",
    "l8",
    "l9",
    "latin10",
    "latin2",
    "latin3",
    "latin4",
    "latin5",
    "latin6",
    "latin7",
    "latin8",
    "latin9",
    "mac_centeuro",
    "mac_cyrillic",
    "mac_greek",
    "mac_iceland",
    "mac_latin2",
    "mac_roman",
    "mac_turkish",
    "maccentraleurope",
    "maccyrillic",
    "macgreek",
    "maciceland",
    "macintosh",
    "maclatin2",
    "macroman",
    "macturkish",
    "ms932",
    "ms936",
    "ms949",
    "ms950",
    "ms_kanji",
    "mskanji",
    "s_jis",
    "shift_jis",
    "shiftjis",
    "sjis",
    "thai",
    "u_jis",
    "uhc",
    "ujis",
    "us",
    "us_ascii",
    "windows_1250",
    "windows_1251",
    "windows_1252",
    "windows_1253",
    "windows_1254",
    "windows_1255",
    "windows_1256",
    "windows_1257",
    "windows_1258",
    "windows_31j",
    "x_mac_japanese",
    "x_mac_korean",
    "x_mac_simp_chinese",
    "x_mac_trad_chinese",
  };

  for (std::string_view n : kAsciiAliases)
    if (name == n) return Codec::AsciiCompatible;

  throw std::runtime_error("declares the '" + name +
                           "' encoding, which cognity cannot decode");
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
  return bytes;
}
