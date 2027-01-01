#include "../include/lsp_server.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <tree_sitter/api.h>
#include <nlohmann/json.hpp>

#include "../include/cognitive_complexity.h"
#include "../include/compatibility.h"
#include "../include/config.h"
#include "../include/file_operations.h"
#include "../include/languages.h"
#include "../include/sourcing.h"
#include "../include/ts_handles.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

constexpr const char* kServerName = "cognity-lsp";
constexpr size_t kMaxHeaderLineBytes = 8192;
constexpr size_t kMaxFrameBytes = size_t{256} * 1024 * 1024;

std::string to_lower_ascii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

std::string trim_ascii(const std::string& text) {
  size_t begin = 0;
  while (begin < text.size() &&
         std::isspace(static_cast<unsigned char>(text[begin])))
    ++begin;
  size_t end = text.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
    --end;
  return text.substr(begin, end - begin);
}

std::string path_key(const fs::path& path) {
  std::string key = path.generic_string();
#ifdef _WIN32
  for (char& c : key) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
#endif
  return key;
}

fs::path normalize_path(const fs::path& input) {
  std::error_code ec;
  fs::path absolute = fs::absolute(input, ec);
  if (ec) absolute = input;
  ec.clear();
  fs::path canonical = fs::weakly_canonical(absolute, ec);
  if (!ec) return canonical;
  return absolute.lexically_normal();
}

std::optional<unsigned int> hex_value(char c) {
  if (c >= '0' && c <= '9') return static_cast<unsigned int>(c - '0');
  if (c >= 'a' && c <= 'f') return static_cast<unsigned int>(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return static_cast<unsigned int>(c - 'A' + 10);
  return std::nullopt;
}

std::string percent_decode(const std::string& input) {
  std::string decoded;
  decoded.reserve(input.size());
  for (size_t i = 0; i < input.size(); ++i) {
    if (input[i] == '%' && i + 2 < input.size()) {
      const auto high = hex_value(input[i + 1]);
      const auto low = hex_value(input[i + 2]);
      if (high.has_value() && low.has_value()) {
        decoded.push_back(static_cast<char>((*high << 4u) | *low));
        i += 2;
        continue;
      }
    }
    decoded.push_back(input[i]);
  }
  return decoded;
}

bool strip_uri_authority(std::string& rest) {
#ifdef _WIN32
  if (!rest.starts_with('/')) {
    const bool localhost_drive =
      rest.starts_with("localhost/") && rest.size() >= 12 &&
      std::isalpha(static_cast<unsigned char>(rest[10])) && rest[11] == ':';
    if (localhost_drive) {
      rest = rest.substr(9);
      return false;
    }
    return true;
  }
  return false;
#else
  if (rest.starts_with("localhost/")) rest = rest.substr(9);
  return false;
#endif
}

std::optional<fs::path> uri_to_path(const std::string& uri) {
  constexpr std::string_view kPrefix = "file://";
  if (!uri.starts_with(kPrefix)) return std::nullopt;
  std::string rest = uri.substr(kPrefix.size());
  const size_t cut = rest.find_first_of("?#");
  if (cut != std::string::npos) rest.resize(cut);
  const bool unc_authority = strip_uri_authority(rest);
  std::string decoded = percent_decode(rest);
  if (decoded.empty()) return std::nullopt;
#ifdef _WIN32
  if (unc_authority) {
    if (!decoded.starts_with("//")) decoded.insert(0, "//");
  } else if (decoded.size() >= 3 && decoded[0] == '/' &&
             std::isalpha(static_cast<unsigned char>(decoded[1])) &&
             decoded[2] == ':') {
    decoded.erase(0, 1);
  }
#else
  (void)unc_authority;
#endif
  return fs::path(decoded);
}

std::string percent_encode_path(const std::string& path) {
  static constexpr std::string_view kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(path.size());
  for (unsigned char c : path) {
    const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                            c == '_' || c == '~' || c == '/' || c == ':';
    if (unreserved) {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4u]);
      out.push_back(kHex[c & 0x0Fu]);
    }
  }
  return out;
}

std::string path_to_uri(const fs::path& input) {
  const std::string encoded =
    percent_encode_path(normalize_path(input).generic_string());
  if (encoded.starts_with("//")) return "file:" + encoded;
#ifdef _WIN32
  if (encoded.size() >= 2 &&
      std::isalpha(static_cast<unsigned char>(encoded[0])) && encoded[1] == ':')
    return "file:///" + encoded;
  return "file://" + encoded;
#else
  if (!encoded.empty() && encoded.front() == '/') return "file://" + encoded;
  return "file:///" + encoded;
#endif
}

bool path_within(const fs::path& root, const fs::path& path) {
  auto root_it = root.begin();
  auto path_it = path.begin();
  for (; root_it != root.end(); ++root_it, ++path_it) {
    if (path_it == path.end()) return false;
    if (path_key(*root_it) != path_key(*path_it)) return false;
  }
  return true;
}

struct Utf8CodePoint {
  size_t length = 1;
  uint32_t value = 0;
};

Utf8CodePoint decode_utf8(const std::string& source, size_t index,
                          size_t limit) {
  const auto first = static_cast<unsigned char>(source[index]);
  if (first < 0x80u) return Utf8CodePoint{.length = 1, .value = first};
  size_t length = 1;
  if (first >= 0xF0u) {
    length = 4;
  } else if (first >= 0xE0u) {
    length = 3;
  } else if (first >= 0xC0u) {
    length = 2;
  }
  if (index + length > limit) return Utf8CodePoint{.length = 1, .value = first};
  uint32_t code_point = first & ((1u << (7u - length)) - 1u);
  for (size_t k = 1; k < length; ++k) {
    const auto next = static_cast<unsigned char>(source[index + k]);
    if ((next & 0xC0u) != 0x80u)
      return Utf8CodePoint{.length = 1, .value = first};
    code_point = (code_point << 6u) | (next & 0x3Fu);
  }
  return Utf8CodePoint{.length = length, .value = code_point};
}

class SourceLines {
 public:
  explicit SourceLines(const std::string& source) : source_(source) {
    starts_.push_back(0);
    for (size_t i = 0; i < source_.size(); ++i) {
      if (source_[i] == '\r') {
        if (i + 1 < source_.size() && source_[i + 1] == '\n') ++i;
        starts_.push_back(i + 1);
      } else if (source_[i] == '\n') {
        starts_.push_back(i + 1);
      }
    }
  }

  [[nodiscard]] size_t line_count() const { return starts_.size(); }

  [[nodiscard]] size_t line_start(size_t row) const {
    if (row >= starts_.size()) return source_.size();
    return starts_[row];
  }

  [[nodiscard]] size_t line_end(size_t row) const {
    if (row >= starts_.size()) return source_.size();
    size_t end = row + 1 < starts_.size() ? starts_[row + 1] : source_.size();
    while (end > starts_[row] &&
           (source_[end - 1] == '\n' || source_[end - 1] == '\r'))
      --end;
    return end;
  }

  [[nodiscard]] uint32_t utf16_column(size_t row, size_t byte_offset) const {
    const size_t start = line_start(row);
    const size_t end = line_end(row);
    const size_t limit = std::clamp(byte_offset, start, end);
    uint32_t column = 0;
    size_t i = start;
    while (i < limit) {
      const Utf8CodePoint decoded = decode_utf8(source_, i, limit);
      column += decoded.value > 0xFFFFu ? 2u : 1u;
      i += decoded.length;
    }
    return column;
  }

 private:
  const std::string& source_;
  std::vector<size_t> starts_;
};

bool identifier_char(unsigned char c) {
  return std::isalnum(c) != 0 || c == '_' || c == '$' || c >= 0x80u;
}

struct Position {
  uint32_t line = 0;
  uint32_t character = 0;
};

struct Range {
  Position start;
  Position end;
};

struct NameSpan {
  size_t row = 0;
  size_t start = 0;
  size_t end = 0;
};

std::optional<std::string> simple_function_name(const std::string& name) {
  std::string simple = name;
  const size_t separator = simple.rfind("::");
  if (separator != std::string::npos) simple = simple.substr(separator + 2);
  if (simple.empty()) return std::nullopt;
  return simple;
}

bool has_name_boundaries(const std::string& text, size_t position, size_t end) {
  const bool before_ok =
    position == 0 ||
    !identifier_char(static_cast<unsigned char>(text[position - 1]));
  const bool after_ok = end >= text.size() ||
                        !identifier_char(static_cast<unsigned char>(text[end]));
  return before_ok && after_ok;
}

bool is_decorator_line(const std::string& text) {
  size_t first = 0;
  while (first < text.size() && (text[first] == ' ' || text[first] == '\t'))
    ++first;
  return first < text.size() && text[first] == '@';
}

bool followed_by_call(const std::string& text, size_t after) {
  size_t next = after;
  while (next < text.size() &&
         std::isspace(static_cast<unsigned char>(text[next])))
    ++next;
  return next < text.size() && (text[next] == '(' || text[next] == '[');
}

struct LineNameMatches {
  std::optional<NameSpan> fallback;
  std::optional<NameSpan> preferred;
};

LineNameMatches match_name_in_line(size_t row, size_t line_start,
                                   const std::string& text,
                                   const std::string& simple) {
  LineNameMatches matches;
  size_t from = 0;
  while (from <= text.size()) {
    const size_t position = text.find(simple, from);
    if (position == std::string::npos) break;
    const size_t after = position + simple.size();
    if (has_name_boundaries(text, position, after)) {
      const NameSpan span{
        .row = row, .start = line_start + position, .end = line_start + after};
      if (followed_by_call(text, after)) {
        matches.preferred = span;
        return matches;
      }
      if (!matches.fallback.has_value()) matches.fallback = span;
    }
    from = position + 1;
  }
  return matches;
}

std::optional<NameSpan> find_name_span(const SourceLines& lines,
                                       const std::string& source,
                                       const FunctionComplexity& function) {
  const auto simple = simple_function_name(function.name);
  if (!simple.has_value() || lines.line_count() == 0) return std::nullopt;
  const size_t start_row =
    std::min<size_t>(function.row, lines.line_count() - 1);
  const size_t end_row =
    std::min<size_t>(function.end_row, lines.line_count() - 1);
  const size_t limit = std::min(end_row, start_row + 64);
  std::optional<NameSpan> fallback;
  for (size_t row = start_row; row <= limit; ++row) {
    const size_t line_start = lines.line_start(row);
    const size_t line_end = lines.line_end(row);
    const std::string text = source.substr(line_start, line_end - line_start);
    if (is_decorator_line(text)) continue;
    const LineNameMatches matches =
      match_name_in_line(row, line_start, text, *simple);
    if (matches.preferred.has_value()) return matches.preferred;
    if (!fallback.has_value()) fallback = matches.fallback;
  }
  return fallback;
}

Range name_range(const SourceLines& lines, const std::string& source,
                 const FunctionComplexity& function) {
  if (const auto span = find_name_span(lines, source, function)) {
    return Range{
      .start =
        Position{.line = static_cast<uint32_t>(span->row),
                 .character = lines.utf16_column(span->row, span->start)},
      .end = Position{.line = static_cast<uint32_t>(span->row),
                      .character = lines.utf16_column(span->row, span->end)}};
  }
  const size_t row = std::min<size_t>(function.row, lines.line_count() - 1);
  const size_t start = lines.line_start(row);
  const size_t end = lines.line_end(row);
  const size_t byte = start + std::min<size_t>(function.start_col, end - start);
  return Range{.start = Position{.line = static_cast<uint32_t>(row),
                                 .character = lines.utf16_column(row, byte)},
               .end = Position{.line = static_cast<uint32_t>(row),
                               .character = lines.utf16_column(row, end)}};
}

Range function_range(const SourceLines& lines,
                     const FunctionComplexity& function) {
  const size_t start_row =
    std::min<size_t>(function.row, lines.line_count() - 1);
  const size_t end_row =
    std::min<size_t>(function.end_row, lines.line_count() - 1);
  return Range{
    .start = Position{.line = static_cast<uint32_t>(start_row), .character = 0},
    .end = Position{
      .line = static_cast<uint32_t>(end_row),
      .character = lines.utf16_column(end_row, lines.line_end(end_row))}};
}

json position_json(const Position& position) {
  return json{{"line", position.line}, {"character", position.character}};
}

json range_json(const Range& range) {
  return json{{"start", position_json(range.start)},
              {"end", position_json(range.end)}};
}

enum class FrameStatus : std::uint8_t { Frame, EndOfInput, Error };

enum class LengthParseStatus : std::uint8_t { Ok, Invalid, TooLarge };

LengthParseStatus parse_content_length(const std::string& value,
                                       size_t& parsed) {
  if (value.empty()) return LengthParseStatus::Invalid;
  size_t result = 0;
  for (char c : value) {
    if (c < '0' || c > '9') return LengthParseStatus::Invalid;
    result = result * 10 + static_cast<size_t>(c - '0');
    if (result > kMaxFrameBytes) return LengthParseStatus::TooLarge;
  }
  parsed = result;
  return LengthParseStatus::Ok;
}

enum class HeaderLineKind : std::uint8_t { Continue, EndHeaders, Error };

HeaderLineKind parse_header_line(std::string& line, bool& has_length,
                                 size_t& content_length, std::string& error) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
  if (line.empty()) return HeaderLineKind::EndHeaders;
  if (line.size() > kMaxHeaderLineBytes) {
    error = "a header line is too long";
    return HeaderLineKind::Error;
  }
  const size_t colon = line.find(':');
  if (colon == std::string::npos) {
    error = "a header has no value";
    return HeaderLineKind::Error;
  }
  const std::string name = to_lower_ascii(line.substr(0, colon));
  if (name != "content-length") return HeaderLineKind::Continue;
  const std::string value = trim_ascii(line.substr(colon + 1));
  size_t parsed = 0;
  const LengthParseStatus status = parse_content_length(value, parsed);
  if (status == LengthParseStatus::Invalid) {
    error = "Content-Length is not a number";
    return HeaderLineKind::Error;
  }
  if (status == LengthParseStatus::TooLarge) {
    error = "a frame exceeds the size limit";
    return HeaderLineKind::Error;
  }
  content_length = parsed;
  has_length = true;
  return HeaderLineKind::Continue;
}

FrameStatus read_frame_body(size_t content_length, std::string& body,
                            std::string& error) {
  body.resize(content_length);
  if (content_length > 0) {
    std::cin.read(body.data(), static_cast<std::streamsize>(content_length));
    if (std::cin.gcount() != static_cast<std::streamsize>(content_length)) {
      error = "the input ended inside a frame";
      return FrameStatus::Error;
    }
  }
  return FrameStatus::Frame;
}

FrameStatus read_frame(std::string& body, std::string& error) {
  bool started = false;
  bool has_length = false;
  size_t content_length = 0;
  std::string line;
  while (true) {
    if (!std::getline(std::cin, line)) {
      if (std::cin.eof() && !started) return FrameStatus::EndOfInput;
      error = "the input ended inside a header";
      return FrameStatus::Error;
    }
    started = true;
    const HeaderLineKind kind =
      parse_header_line(line, has_length, content_length, error);
    if (kind == HeaderLineKind::EndHeaders) break;
    if (kind == HeaderLineKind::Error) return FrameStatus::Error;
  }
  if (!has_length) {
    error = "a frame has no Content-Length";
    return FrameStatus::Error;
  }
  return read_frame_body(content_length, body, error);
}

bool write_json(const json& message) {
  const std::string body = message.dump();
  std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body;
  std::cout.flush();
  return static_cast<bool>(std::cout);
}

bool valid_request_id(const json& id) {
  return id.is_string() || id.is_number_integer() || id.is_number_unsigned();
}

std::optional<int> read_int(const json& value) {
  if (value.is_number_integer()) return value.get<int>();
  if (value.is_number_unsigned()) {
    const auto parsed = value.get<unsigned long long>();
    if (parsed <=
        static_cast<unsigned long long>(std::numeric_limits<int>::max()))
      return static_cast<int>(parsed);
  }
  return std::nullopt;
}

struct FolderState {
  fs::path root;
  LoadedConfig config;
};

struct DocumentState {
  std::string uri;
  std::string text;
  int version = 0;
  bool has_path = false;
  fs::path path;
};

bool append_workspace_folders(const json& folders,
                              std::vector<fs::path>& roots) {
  if (!folders.is_array()) return false;
  for (const auto& folder : folders) {
    if (!folder.is_object() || !folder.contains("uri") ||
        !folder["uri"].is_string())
      return false;
    const auto path = uri_to_path(folder["uri"].get<std::string>());
    if (path.has_value()) roots.push_back(normalize_path(*path));
  }
  return true;
}

bool parse_root_uri(const json& params, std::optional<fs::path>& fallback) {
  if (!params.contains("rootUri") || params["rootUri"].is_null()) return true;
  if (!params["rootUri"].is_string()) return false;
  const auto path = uri_to_path(params["rootUri"].get<std::string>());
  if (path.has_value()) fallback = normalize_path(*path);
  return true;
}

bool parse_root_path(const json& params, std::optional<fs::path>& fallback) {
  if (!params.contains("rootPath") || params["rootPath"].is_null()) return true;
  if (!params["rootPath"].is_string()) return false;
  fallback = normalize_path(fs::path(params["rootPath"].get<std::string>()));
  return true;
}

fs::path current_workspace_root() {
  std::error_code ec;
  const fs::path current = fs::current_path(ec);
  return normalize_path(ec ? fs::path(".") : current);
}

const json* find_text_document(const json& params) {
  if (!params.is_object()) return nullptr;
  const auto text_document = params.find("textDocument");
  if (text_document == params.end() || !text_document->is_object())
    return nullptr;
  return &*text_document;
}

bool has_incremental_range(const json& changes) {
  for (const auto& change : changes) {
    if (!change.is_object()) continue;
    const auto range = change.find("range");
    if (range != change.end() && !range->is_null()) return true;
  }
  return false;
}

std::optional<std::string> last_change_text(const json& changes) {
  if (changes.empty()) return std::nullopt;
  const auto& last = changes.back();
  if (!last.is_object()) return std::nullopt;
  const auto text = last.find("text");
  if (text == last.end() || !text->is_string()) return std::nullopt;
  return text->get<std::string>();
}

void apply_document_version(const json& text_document,
                            DocumentState& document) {
  const auto version = text_document.find("version");
  if (version == text_document.end()) return;
  if (const auto parsed = read_int(*version)) document.version = *parsed;
}

class Server {
 public:
  int run() {
    while (true) {
      std::string body;
      std::string error;
      const FrameStatus status = read_frame(body, error);
      if (status == FrameStatus::Error) {
        std::cerr << kServerName << ": cannot read the next message: " << error
                  << '\n';
        return 1;
      }
      if (status == FrameStatus::EndOfInput) return shutting_down_ ? 0 : 1;
      json message;
      if (!parse_message(body, message)) continue;
      if (const auto exit_code = handle_message(message)) return *exit_code;
    }
  }

 private:
  bool parse_message(const std::string& body, json& message) {
    try {
      message = json::parse(body);
    } catch (const json::parse_error&) {
      send_error(json(nullptr), -32700, "the message is not valid JSON");
      return false;
    }
    if (!message.is_object()) {
      send_error(
        json(nullptr), -32600,
        "the message is not a JSON-RPC request, response, or notification");
      return false;
    }
    if (!message.contains("method")) return false;
    if (!message["method"].is_string()) {
      const json id = message.contains("id") && valid_request_id(message["id"])
                        ? message["id"]
                        : json(nullptr);
      send_error(
        id, -32600,
        "the message is not a JSON-RPC request, response, or notification");
      return false;
    }
    return true;
  }

  [[nodiscard]] static json params_for(const json& message) {
    if (message.contains("params")) return message["params"];
    return json::object();
  }

  std::optional<int> handle_message(const json& message) {
    const std::string method = message["method"].get<std::string>();
    if (message.contains("id")) {
      if (!handle_request_message(method, message)) return 1;
      return std::nullopt;
    }
    if (method == "exit") return shutting_down_ ? 0 : 1;
    if (shutting_down_) return std::nullopt;
    handle_notification(method, params_for(message));
    return std::nullopt;
  }

  bool handle_request_message(const std::string& method, const json& message) {
    if (!valid_request_id(message["id"])) {
      send_error(json(nullptr), -32600,
                 "a request id must be an integer or a string");
      return true;
    }
    if (shutting_down_) {
      send_error(message["id"], -32600, "the server is shutting down");
      return true;
    }
    return handle_request(method, params_for(message), message["id"]);
  }

  bool handle_request(const std::string& method, const json& params,
                      const json& id) {
    if (method == "initialize") {
      if (initialized_) {
        send_error(id, -32600, "the server is already initialized");
        return true;
      }
      return handle_initialize(params, id);
    }
    if (!initialized_) {
      send_error(id, -32002, "the server is not initialized");
      return true;
    }
    if (method == "shutdown") {
      shutting_down_ = true;
      send_result(id, json(nullptr));
      return true;
    }
    send_error(id, -32601, "unsupported request: " + method);
    return true;
  }

  bool invalid_parameters(const json& id) {
    send_error(id, -32602, "invalid parameters");
    return true;
  }

  void send_initialize_result(const json& id) {
    const json result = {{"capabilities", {{"textDocumentSync", 1}}},
                         {"serverInfo",
                          {{"name", kServerName},
                           {"version", compatibility::driver_version(false)}}}};
    send_result(id, result);
  }

  bool handle_initialize(const json& params, const json& id) {
    if (!params.is_object()) return invalid_parameters(id);
    std::vector<fs::path> roots;
    std::optional<fs::path> fallback;
    if (params.contains("workspaceFolders") &&
        !params["workspaceFolders"].is_null()) {
      if (!append_workspace_folders(params["workspaceFolders"], roots))
        return invalid_parameters(id);
    }
    if (!parse_root_uri(params, fallback)) return invalid_parameters(id);
    if (!fallback.has_value() && !parse_root_path(params, fallback))
      return invalid_parameters(id);
    if (roots.empty()) {
      if (fallback.has_value()) {
        roots.push_back(*fallback);
      } else {
        roots.push_back(current_workspace_root());
      }
    }
    root_paths_ = std::move(roots);
    load_folders();
    initialized_ = true;
    send_initialize_result(id);
    return true;
  }

  void load_folders() {
    folders_.clear();
    for (const auto& root : root_paths_) folders_.push_back(load_folder(root));
    if (folders_.empty())
      folders_.push_back(load_folder(current_workspace_root()));
  }

  FolderState load_folder(const fs::path& root) {
    FolderState state;
    state.root = normalize_path(root);
    ConfigResolutionResult resolution =
      resolve_config(state.root.string(), {}, CLI_PARSE_RESULT{});
    for (const auto& warning : resolution.warnings)
      std::cerr << kServerName << ": " << warning << '\n';
    if (!resolution.ok) {
      std::cerr << kServerName << ": " << resolution.error << '\n';
      return state;
    }
    state.config = std::move(resolution.config);
    state.config.args = std::move(resolution.args);
    return state;
  }

  [[nodiscard]] const FolderState* folder_for_path(const fs::path& path) const {
    const FolderState* best = nullptr;
    size_t best_depth = 0;
    for (const auto& folder : folders_) {
      if (!path_within(folder.root, path)) continue;
      const auto depth = static_cast<size_t>(
        std::distance(folder.root.begin(), folder.root.end()));
      if (best == nullptr || depth >= best_depth) {
        best = &folder;
        best_depth = depth;
      }
    }
    if (best == nullptr) return folders_.empty() ? nullptr : &folders_.front();
    return best;
  }

  [[nodiscard]] bool is_excluded(const FolderState& folder,
                                 const fs::path& path) const {
    const auto& excludes = folder.config.args.excludes;
    if (excludes.empty()) return false;
    sourcing::detail::ExcludeMatcher matcher(excludes);
    const fs::path candidate = normalize_path(path);
    if (matcher.matches(candidate, folder.root)) return true;
    for (const auto& relative : folder.config.args.paths) {
      const fs::path anchor = normalize_path(folder.root / relative);
      if (matcher.matches(candidate, anchor)) return true;
    }
    return false;
  }

  [[nodiscard]] bool is_open_key(const std::string& key) const {
    for (const auto& entry : documents_) {
      if (entry.second.has_path && path_key(entry.second.path) == key)
        return true;
    }
    return false;
  }

  [[nodiscard]] bool is_open_path(const fs::path& path) const {
    return is_open_key(path_key(path));
  }

  [[nodiscard]] std::vector<json> diagnostics_for(
    const std::string& source, const std::string& path, Language lang,
    const LoadedConfig& config) const {
    std::vector<json> diagnostics;
    if (!config.lsp.diagnostics || lang == Language::Unknown ||
        !sourcing::detail::language_is_selected(lang, config.args.languages))
      return diagnostics;
    const LanguageInfo* info = language_info(lang);
    if (info == nullptr) return diagnostics;
    const unsigned int threshold = static_cast<unsigned int>(
      std::max(0, config.args.max_complexity_allowed));
    TsParser parser(ts_parser_new());
    if (!parser) {
      std::cerr << kServerName << ": cannot create a parser\n";
      return diagnostics;
    }
    if (!ts_parser_set_language(parser.get(), info->grammar(path))) {
      std::cerr << kServerName << ": cannot load the language grammar for "
                << path << '\n';
      return diagnostics;
    }
    try {
      const FileAnalysis analysis =
        analyze_normalized_complexity(source, parser.get(), lang, false,
                                      config.args.no_ignore, false, threshold);
      const SourceLines lines(source);
      for (const auto& function : analysis.functions) {
        if (function.complexity <= threshold) continue;
        const Range range =
          config.lsp.diagnostic_range == LspDiagnosticRange::Function
            ? function_range(lines, function)
            : name_range(lines, source, function);
        diagnostics.push_back(json{
          {"range", range_json(range)},
          {"severity", 2},
          {"code", "cognitive-complexity"},
          {"source", "cognity"},
          {"message", "cognitive complexity " +
                        std::to_string(function.complexity) +
                        " exceeds the allowed " + std::to_string(threshold)}});
      }
    } catch (const std::runtime_error& e) {
      std::cerr << kServerName << ": " << path << ": " << e.what() << '\n';
    }
    return diagnostics;
  }

  [[nodiscard]] std::vector<json> diagnostics_for_file(
    const fs::path& path, const FolderState& folder) const {
    if (!folder.config.lsp.diagnostics) return {};
    if (is_excluded(folder, path)) return {};
    const Language lang = language_from_path(path.string());
    if (lang == Language::Unknown || !sourcing::detail::language_is_selected(
                                       lang, folder.config.args.languages))
      return {};
    std::string mutable_path = path.string();
    std::string normalized;
    try {
      normalized = decode_source(load_file_content(mutable_path), lang);
    } catch (const std::runtime_error& e) {
      std::cerr << kServerName << ": " << path.string() << ": " << e.what()
                << '\n';
      return {};
    }
    return diagnostics_for(normalized, path.string(), lang, folder.config);
  }

  void publish_diagnostics(const std::string& uri,
                           const std::vector<json>& diagnostics,
                           std::optional<int> version) {
    json array = json::array();
    for (const auto& diagnostic : diagnostics) array.push_back(diagnostic);
    json params;
    params["uri"] = uri;
    params["diagnostics"] = std::move(array);
    if (version.has_value()) params["version"] = *version;
    json message;
    message["jsonrpc"] = "2.0";
    message["method"] = "textDocument/publishDiagnostics";
    message["params"] = std::move(params);
    write_json(message);
  }

  void analyze_document(const DocumentState& document) {
    std::vector<json> diagnostics;
    if (document.has_path) {
      const FolderState* folder = folder_for_path(document.path);
      if (folder != nullptr && !is_excluded(*folder, document.path)) {
        const Language lang = language_from_path(document.path.string());
        diagnostics =
          diagnostics_for(normalize_decoded_source(document.text, lang),
                          document.path.string(), lang, folder->config);
      }
    }
    publish_diagnostics(document.uri, diagnostics, document.version);
  }

  void handle_initialize_document(const json& params) {
    if (!params.is_object()) return;
    const auto text_document = params.find("textDocument");
    if (text_document == params.end() || !text_document->is_object()) return;
    const auto uri = text_document->find("uri");
    const auto text = text_document->find("text");
    if (uri == text_document->end() || !uri->is_string() ||
        text == text_document->end() || !text->is_string())
      return;
    DocumentState document;
    document.uri = uri->get<std::string>();
    document.text = text->get<std::string>();
    const auto version = text_document->find("version");
    if (version != text_document->end()) {
      if (const auto parsed = read_int(*version)) document.version = *parsed;
    }
    const auto path = uri_to_path(document.uri);
    if (path.has_value()) {
      document.has_path = true;
      document.path = normalize_path(*path);
      scanned_uris_.erase(path_key(document.path));
    }
    const std::string key = document.uri;
    documents_[key] = std::move(document);
    analyze_document(documents_[key]);
  }

  void handle_change_document(const json& params) {
    const json* text_document = find_text_document(params);
    if (text_document == nullptr) return;
    const auto uri = text_document->find("uri");
    if (uri == text_document->end() || !uri->is_string()) return;
    const std::string key = uri->get<std::string>();
    const auto document = documents_.find(key);
    if (document == documents_.end()) return;
    const auto changes = params.find("contentChanges");
    if (changes == params.end() || !changes->is_array()) return;
    if (has_incremental_range(*changes)) {
      std::cerr << kServerName << ": " << key
                << ": ignoring an incremental change, cognity declares full "
                   "document sync\n";
      return;
    }
    const auto text = last_change_text(*changes);
    if (!text.has_value()) return;
    document->second.text = *text;
    apply_document_version(*text_document, document->second);
    analyze_document(document->second);
  }

  void handle_close_document(const json& params) {
    if (!params.is_object()) return;
    const auto text_document = params.find("textDocument");
    if (text_document == params.end() || !text_document->is_object()) return;
    const auto uri = text_document->find("uri");
    if (uri == text_document->end() || !uri->is_string()) return;
    const std::string key = uri->get<std::string>();
    std::optional<DocumentState> closed;
    const auto document = documents_.find(key);
    if (document != documents_.end()) {
      closed = std::move(document->second);
      documents_.erase(document);
    }
    if (closed.has_value() && closed->has_path) {
      const std::string path_id = path_key(closed->path);
      scanned_uris_.erase(path_id);
      const FolderState* folder = folder_for_path(closed->path);
      if (folder != nullptr && folder->config.lsp.diagnostics &&
          folder->config.lsp.workspace_diagnostics) {
        const auto diagnostics = diagnostics_for_file(closed->path, *folder);
        publish_diagnostics(closed->uri, diagnostics, std::nullopt);
        if (!diagnostics.empty()) scanned_uris_[path_id] = closed->uri;
        return;
      }
    }
    publish_diagnostics(key, {}, std::nullopt);
  }

  void reload_workspace() {
    load_folders();
    for (auto& entry : documents_) analyze_document(entry.second);
    scan_workspace();
  }

  void handle_change_configuration(const json& /*params*/) {
    reload_workspace();
  }

  [[nodiscard]] static std::optional<fs::path> folder_uri_path(
    const json& folder) {
    if (!folder.is_object() || !folder.contains("uri") ||
        !folder["uri"].is_string())
      return std::nullopt;
    const auto path = uri_to_path(folder["uri"].get<std::string>());
    if (!path.has_value()) return std::nullopt;
    return normalize_path(*path);
  }

  void remove_workspace_root(const json& folder) {
    const auto path = folder_uri_path(folder);
    if (!path.has_value()) return;
    const std::string key = path_key(*path);
    std::erase_if(root_paths_,
                  [&](const fs::path& root) { return path_key(root) == key; });
  }

  void add_workspace_root(const json& folder) {
    const auto path = folder_uri_path(folder);
    if (!path.has_value()) return;
    const std::string key = path_key(*path);
    const bool exists = std::ranges::any_of(
      root_paths_, [&](const fs::path& root) { return path_key(root) == key; });
    if (!exists) root_paths_.push_back(*path);
  }

  void apply_removed_workspace_folders(const json& event) {
    const auto removed = event.find("removed");
    if (removed == event.end() || !removed->is_array()) return;
    for (const auto& folder : *removed) remove_workspace_root(folder);
  }

  void apply_added_workspace_folders(const json& event) {
    const auto added = event.find("added");
    if (added == event.end() || !added->is_array()) return;
    for (const auto& folder : *added) add_workspace_root(folder);
  }

  void handle_change_workspace_folders(const json& params) {
    if (!params.is_object()) return;
    const auto event = params.find("event");
    if (event == params.end() || !event->is_object()) return;
    apply_removed_workspace_folders(*event);
    apply_added_workspace_folders(*event);
    reload_workspace();
  }

  [[nodiscard]] static std::vector<std::string> folder_scan_inputs(
    const FolderState& folder) {
    std::vector<std::string> inputs;
    if (folder.config.args.paths.empty()) {
      inputs.push_back(folder.root.string());
      return inputs;
    }
    for (const auto& relative : folder.config.args.paths)
      inputs.push_back((folder.root / relative).string());
    return inputs;
  }

  [[nodiscard]] static std::vector<std::string> workspace_files(
    const FolderState& folder) {
    const auto inputs = folder_scan_inputs(folder);
    std::vector<std::string> files;
    SourcingReport report;
    collect_source_files(inputs, folder.config.args.languages,
                         folder.config.args.excludes, files, false, &report,
                         false);
    return files;
  }

  void clear_scanned_uri(const std::string& key) {
    const auto existing = scanned_uris_.find(key);
    if (existing == scanned_uris_.end()) return;
    publish_diagnostics(existing->second, {}, std::nullopt);
    scanned_uris_.erase(existing);
  }

  void update_workspace_file(const FolderState& folder, const fs::path& path,
                             std::set<std::string>& seen) {
    if (is_excluded(folder, path) || is_open_path(path)) return;
    const std::string key = path_key(path);
    seen.insert(key);
    const auto diagnostics = diagnostics_for_file(path, folder);
    if (!diagnostics.empty()) {
      const std::string uri = path_to_uri(path);
      scanned_uris_[key] = uri;
      publish_diagnostics(uri, diagnostics, std::nullopt);
      return;
    }
    clear_scanned_uri(key);
  }

  void scan_folder(const FolderState& folder, std::set<std::string>& seen) {
    for (const std::string& file : workspace_files(folder)) {
      const fs::path path = normalize_path(fs::path(file));
      update_workspace_file(folder, path, seen);
    }
  }

  void clear_stale_scanned_uris(const std::set<std::string>& seen) {
    std::vector<std::string> stale;
    for (const auto& entry : scanned_uris_) {
      if (!is_open_key(entry.first) && !seen.contains(entry.first))
        stale.push_back(entry.first);
    }
    for (const std::string& key : stale) clear_scanned_uri(key);
  }

  void scan_workspace() {
    std::set<std::string> seen;
    for (const auto& folder : folders_) {
      if (!folder.config.lsp.workspace_diagnostics ||
          !folder.config.lsp.diagnostics)
        continue;
      scan_folder(folder, seen);
    }
    clear_stale_scanned_uris(seen);
  }

  void handle_notification(const std::string& method, const json& params) {
    if (method == "initialized") {
      if (initialized_ && !initialized_notified_) {
        initialized_notified_ = true;
        scan_workspace();
      }
      return;
    }
    if (!initialized_) return;
    if (method == "textDocument/didOpen") {
      handle_initialize_document(params);
      return;
    }
    if (method == "textDocument/didChange") {
      handle_change_document(params);
      return;
    }
    if (method == "textDocument/didClose") {
      handle_close_document(params);
      return;
    }
    if (method == "workspace/didChangeConfiguration") {
      handle_change_configuration(params);
      return;
    }
    if (method == "workspace/didChangeWorkspaceFolders") {
      handle_change_workspace_folders(params);
      return;
    }
  }

  void send_result(const json& id, const json& result) {
    json message;
    message["jsonrpc"] = "2.0";
    message["id"] = id;
    message["result"] = result;
    write_json(message);
  }

  void send_error(const json& id, int code, const std::string& message_text) {
    json message;
    message["jsonrpc"] = "2.0";
    message["id"] = id;
    message["error"] = {{"code", code}, {"message", message_text}};
    write_json(message);
  }

  bool initialized_ = false;
  bool initialized_notified_ = false;
  bool shutting_down_ = false;
  std::vector<fs::path> root_paths_;
  std::vector<FolderState> folders_;
  std::map<std::string, DocumentState> documents_;
  std::map<std::string, std::string> scanned_uris_;
};

}  // namespace

int run_lsp_server() {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  try {
    Server server;
    return server.run();
  } catch (const std::exception& e) {
    std::cerr << kServerName << ": " << e.what() << '\n';
    return 1;
  }
}
