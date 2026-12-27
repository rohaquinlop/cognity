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
#include "../include/config.h"
#include "../include/file_operations.h"
#include "../include/languages.h"
#include "../include/sourcing.h"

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
#ifdef COGNITY_VERSION
constexpr const char* kServerVersion = COGNITY_VERSION;
#else
constexpr const char* kServerVersion = "0.1";
#endif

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

std::optional<fs::path> uri_to_path(const std::string& uri) {
  constexpr std::string_view kPrefix = "file://";
  if (!uri.starts_with(kPrefix)) return std::nullopt;
  std::string rest = uri.substr(kPrefix.size());
  const size_t cut = rest.find_first_of("?#");
  if (cut != std::string::npos) rest.resize(cut);
#ifdef _WIN32
  bool unc_authority = false;
  if (!rest.starts_with('/')) {
    const bool localhost_drive =
      rest.starts_with("localhost/") && rest.size() >= 12 &&
      std::isalpha(static_cast<unsigned char>(rest[10])) && rest[11] == ':';
    if (localhost_drive) {
      rest = rest.substr(9);
    } else {
      unc_authority = true;
    }
  }
#else
  if (rest.starts_with("localhost/")) rest = rest.substr(9);
#endif
  std::string decoded;
  decoded.reserve(rest.size());
  for (size_t i = 0; i < rest.size(); ++i) {
    if (rest[i] == '%' && i + 2 < rest.size()) {
      const auto high = hex_value(rest[i + 1]);
      const auto low = hex_value(rest[i + 2]);
      if (high.has_value() && low.has_value()) {
        decoded.push_back(static_cast<char>((*high << 4u) | *low));
        i += 2;
        continue;
      }
    }
    decoded.push_back(rest[i]);
  }
  if (decoded.empty()) return std::nullopt;
#ifdef _WIN32
  if (unc_authority) {
    if (!decoded.starts_with("//")) decoded.insert(0, "//");
  } else if (decoded.size() >= 3 && decoded[0] == '/' &&
             std::isalpha(static_cast<unsigned char>(decoded[1])) &&
             decoded[2] == ':') {
    decoded.erase(0, 1);
  }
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
      const auto first = static_cast<unsigned char>(source_[i]);
      size_t length = 1;
      uint32_t code_point = first;
      if (first >= 0xF0u) {
        length = 4;
      } else if (first >= 0xE0u) {
        length = 3;
      } else if (first >= 0xC0u) {
        length = 2;
      }
      if (first >= 0x80u) {
        if (i + length > limit) {
          length = 1;
          code_point = first;
        } else {
          code_point = first & ((1u << (7u - length)) - 1u);
          bool valid = true;
          for (size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(source_[i + k]);
            if ((next & 0xC0u) != 0x80u) {
              valid = false;
              break;
            }
            code_point = (code_point << 6u) | (next & 0x3Fu);
          }
          if (!valid) {
            length = 1;
            code_point = first;
          }
        }
      }
      column += code_point > 0xFFFFu ? 2u : 1u;
      i += length;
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

std::optional<NameSpan> find_name_span(const SourceLines& lines,
                                       const std::string& source,
                                       const FunctionComplexity& function) {
  std::string simple = function.name;
  const size_t separator = simple.rfind("::");
  if (separator != std::string::npos) simple = simple.substr(separator + 2);
  if (simple.empty()) return std::nullopt;
  if (lines.line_count() == 0) return std::nullopt;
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
    size_t first = 0;
    while (first < text.size() && (text[first] == ' ' || text[first] == '\t'))
      ++first;
    if (first < text.size() && text[first] == '@') continue;
    size_t from = 0;
    while (from <= text.size()) {
      const size_t position = text.find(simple, from);
      if (position == std::string::npos) break;
      const bool before_ok =
        position == 0 ||
        !identifier_char(static_cast<unsigned char>(text[position - 1]));
      const size_t after = position + simple.size();
      const bool after_ok =
        after >= text.size() ||
        !identifier_char(static_cast<unsigned char>(text[after]));
      if (before_ok && after_ok) {
        size_t next = after;
        while (next < text.size() &&
               std::isspace(static_cast<unsigned char>(text[next])))
          ++next;
        NameSpan span{.row = row,
                      .start = line_start + position,
                      .end = line_start + after};
        if (next < text.size() && (text[next] == '(' || text[next] == '['))
          return span;
        if (!fallback.has_value()) fallback = span;
      }
      from = position + 1;
    }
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
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) break;
    if (line.size() > kMaxHeaderLineBytes) {
      error = "a header line is too long";
      return FrameStatus::Error;
    }
    const size_t colon = line.find(':');
    if (colon == std::string::npos) {
      error = "a header has no value";
      return FrameStatus::Error;
    }
    const std::string name = to_lower_ascii(line.substr(0, colon));
    const std::string value = trim_ascii(line.substr(colon + 1));
    if (name != "content-length") continue;
    if (value.empty()) {
      error = "Content-Length is not a number";
      return FrameStatus::Error;
    }
    size_t parsed = 0;
    for (char c : value) {
      if (c < '0' || c > '9') {
        error = "Content-Length is not a number";
        return FrameStatus::Error;
      }
      parsed = parsed * 10 + static_cast<size_t>(c - '0');
      if (parsed > kMaxFrameBytes) {
        error = "a frame exceeds the size limit";
        return FrameStatus::Error;
      }
    }
    content_length = parsed;
    has_length = true;
  }
  if (!has_length) {
    error = "a frame has no Content-Length";
    return FrameStatus::Error;
  }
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
      try {
        message = json::parse(body);
      } catch (const json::parse_error&) {
        send_error(json(nullptr), -32700, "the message is not valid JSON");
        continue;
      }
      if (!message.is_object()) {
        send_error(
          json(nullptr), -32600,
          "the message is not a JSON-RPC request, response, or notification");
        continue;
      }
      if (!message.contains("method")) continue;
      if (!message["method"].is_string()) {
        const json id =
          message.contains("id") && valid_request_id(message["id"])
            ? message["id"]
            : json(nullptr);
        send_error(
          id, -32600,
          "the message is not a JSON-RPC request, response, or notification");
        continue;
      }
      const std::string method = message["method"].get<std::string>();
      const bool has_id = message.contains("id");
      if (has_id) {
        if (!valid_request_id(message["id"])) {
          send_error(json(nullptr), -32600,
                     "a request id must be an integer or a string");
          continue;
        }
        if (shutting_down_) {
          send_error(message["id"], -32600, "the server is shutting down");
          continue;
        }
        const json params =
          message.contains("params") ? message["params"] : json::object();
        if (!handle_request(method, params, message["id"])) return 1;
        continue;
      }
      if (method == "exit") return shutting_down_ ? 0 : 1;
      if (shutting_down_) continue;
      const json params =
        message.contains("params") ? message["params"] : json::object();
      handle_notification(method, params);
    }
  }

 private:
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

  bool handle_initialize(const json& params, const json& id) {
    if (!params.is_object()) {
      send_error(id, -32602, "invalid parameters");
      return true;
    }
    std::vector<fs::path> roots;
    std::optional<fs::path> fallback;
    if (params.contains("workspaceFolders") &&
        !params["workspaceFolders"].is_null()) {
      const auto& folders = params["workspaceFolders"];
      if (!folders.is_array()) {
        send_error(id, -32602, "invalid parameters");
        return true;
      }
      for (const auto& folder : folders) {
        if (!folder.is_object() || !folder.contains("uri") ||
            !folder["uri"].is_string()) {
          send_error(id, -32602, "invalid parameters");
          return true;
        }
        const auto path = uri_to_path(folder["uri"].get<std::string>());
        if (path.has_value()) roots.push_back(normalize_path(*path));
      }
    }
    if (params.contains("rootUri") && !params["rootUri"].is_null()) {
      if (!params["rootUri"].is_string()) {
        send_error(id, -32602, "invalid parameters");
        return true;
      }
      const auto path = uri_to_path(params["rootUri"].get<std::string>());
      if (path.has_value()) fallback = normalize_path(*path);
    }
    if (!fallback.has_value() && params.contains("rootPath") &&
        !params["rootPath"].is_null()) {
      if (!params["rootPath"].is_string()) {
        send_error(id, -32602, "invalid parameters");
        return true;
      }
      fallback =
        normalize_path(fs::path(params["rootPath"].get<std::string>()));
    }
    if (roots.empty()) {
      if (fallback.has_value()) {
        roots.push_back(*fallback);
      } else {
        std::error_code ec;
        fs::path current = fs::current_path(ec);
        roots.push_back(normalize_path(ec ? fs::path(".") : current));
      }
    }
    root_paths_ = std::move(roots);
    load_folders();
    initialized_ = true;
    const json result = {
      {"capabilities", {{"textDocumentSync", 1}}},
      {"serverInfo", {{"name", kServerName}, {"version", kServerVersion}}}};
    send_result(id, result);
    return true;
  }

  void load_folders() {
    folders_.clear();
    for (const auto& root : root_paths_) folders_.push_back(load_folder(root));
    if (folders_.empty()) {
      std::error_code ec;
      fs::path current = fs::current_path(ec);
      folders_.push_back(
        load_folder(normalize_path(ec ? fs::path(".") : current)));
    }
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

  [[nodiscard]] bool is_open_path(const fs::path& path) const {
    const std::string key = path_key(path);
    for (const auto& entry : documents_) {
      if (entry.second.has_path && path_key(entry.second.path) == key)
        return true;
    }
    return false;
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
    TSParser* parser = ts_parser_new();
    if (parser == nullptr) {
      std::cerr << kServerName << ": cannot create a parser\n";
      return diagnostics;
    }
    ts_parser_set_language(parser, info->grammar(path));
    try {
      const FileAnalysis analysis = analyze_file_complexity(
        source, parser, lang, false, config.args.no_ignore, false, threshold);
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
    ts_parser_delete(parser);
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
    std::string bytes;
    try {
      bytes = load_file_content(mutable_path);
    } catch (const std::runtime_error& e) {
      std::cerr << kServerName << ": " << e.what() << '\n';
      return {};
    }
    return diagnostics_for(bytes, path.string(), lang, folder.config);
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
        diagnostics = diagnostics_for(document.text, document.path.string(),
                                      lang, folder->config);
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
    if (!params.is_object()) return;
    const auto text_document = params.find("textDocument");
    if (text_document == params.end() || !text_document->is_object()) return;
    const auto uri = text_document->find("uri");
    if (uri == text_document->end() || !uri->is_string()) return;
    const std::string key = uri->get<std::string>();
    const auto document = documents_.find(key);
    if (document == documents_.end()) return;
    const auto changes = params.find("contentChanges");
    if (changes == params.end() || !changes->is_array()) return;
    for (const auto& change : *changes) {
      if (!change.is_object()) continue;
      const auto range = change.find("range");
      if (range != change.end() && !range->is_null()) {
        std::cerr << kServerName << ": " << key
                  << ": ignoring an incremental change, cognity declares full "
                     "document sync\n";
        return;
      }
    }
    if (changes->empty()) return;
    const auto& last = changes->back();
    if (!last.is_object()) return;
    const auto text = last.find("text");
    if (text == last.end() || !text->is_string()) return;
    document->second.text = text->get<std::string>();
    const auto version = text_document->find("version");
    if (version != text_document->end()) {
      if (const auto parsed = read_int(*version))
        document->second.version = *parsed;
    }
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

  void handle_change_configuration(const json& /*params*/) {
    load_folders();
    for (auto& entry : documents_) analyze_document(entry.second);
    scan_workspace();
  }

  void handle_change_workspace_folders(const json& params) {
    if (!params.is_object()) return;
    const auto event = params.find("event");
    if (event == params.end() || !event->is_object()) return;
    const auto remove_root = [&](const json& folder) {
      if (!folder.is_object() || !folder.contains("uri") ||
          !folder["uri"].is_string())
        return;
      const auto path = uri_to_path(folder["uri"].get<std::string>());
      if (!path.has_value()) return;
      const std::string key = path_key(normalize_path(*path));
      std::erase_if(root_paths_, [&](const fs::path& root) {
        return path_key(root) == key;
      });
    };
    const auto add_root = [&](const json& folder) {
      if (!folder.is_object() || !folder.contains("uri") ||
          !folder["uri"].is_string())
        return;
      const auto path = uri_to_path(folder["uri"].get<std::string>());
      if (!path.has_value()) return;
      const fs::path normalized = normalize_path(*path);
      const std::string key = path_key(normalized);
      const bool exists = std::ranges::any_of(
        root_paths_,
        [&](const fs::path& root) { return path_key(root) == key; });
      if (!exists) root_paths_.push_back(normalized);
    };
    const auto removed = event->find("removed");
    if (removed != event->end() && removed->is_array()) {
      for (const auto& folder : *removed) remove_root(folder);
    }
    const auto added = event->find("added");
    if (added != event->end() && added->is_array()) {
      for (const auto& folder : *added) add_root(folder);
    }
    load_folders();
    for (auto& entry : documents_) analyze_document(entry.second);
    scan_workspace();
  }

  void scan_workspace() {
    std::set<std::string> seen;
    for (const auto& folder : folders_) {
      if (!folder.config.lsp.workspace_diagnostics ||
          !folder.config.lsp.diagnostics)
        continue;
      std::vector<std::string> inputs;
      if (folder.config.args.paths.empty()) {
        inputs.push_back(folder.root.string());
      } else {
        for (const auto& relative : folder.config.args.paths)
          inputs.push_back((folder.root / relative).string());
      }
      std::vector<std::string> files;
      SourcingReport report;
      collect_source_files(inputs, folder.config.args.languages,
                           folder.config.args.excludes, files, false, &report,
                           false);
      for (const std::string& file : files) {
        const fs::path path = normalize_path(fs::path(file));
        if (is_excluded(folder, path)) continue;
        if (is_open_path(path)) continue;
        const std::string key = path_key(path);
        seen.insert(key);
        const auto diagnostics = diagnostics_for_file(path, folder);
        if (!diagnostics.empty()) {
          const std::string uri = path_to_uri(path);
          scanned_uris_[key] = uri;
          publish_diagnostics(uri, diagnostics, std::nullopt);
        } else {
          const auto existing = scanned_uris_.find(key);
          if (existing != scanned_uris_.end()) {
            publish_diagnostics(existing->second, {}, std::nullopt);
            scanned_uris_.erase(existing);
          }
        }
      }
    }
    std::vector<std::string> stale;
    for (const auto& entry : scanned_uris_) {
      bool open = false;
      for (const auto& document : documents_) {
        if (document.second.has_path &&
            path_key(document.second.path) == entry.first) {
          open = true;
          break;
        }
      }
      if (!open && !seen.contains(entry.first)) stale.push_back(entry.first);
    }
    for (const std::string& key : stale) {
      const auto entry = scanned_uris_.find(key);
      if (entry == scanned_uris_.end()) continue;
      publish_diagnostics(entry->second, {}, std::nullopt);
      scanned_uris_.erase(entry);
    }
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
