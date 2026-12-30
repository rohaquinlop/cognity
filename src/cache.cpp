#include "../include/cache.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "../include/compatibility.h"
#include "../include/path_utils.h"
#include "../include/snapshot.h"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr const char* kCacheValuesDir = "v/cache";
constexpr const char* kFunctionsCacheKey = "functions";
constexpr std::size_t kMaxCacheEntries = 64;
constexpr std::size_t kMaxCacheBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;

std::string to_posix_string(const fs::path& path) {
  std::string value = path.string();
#ifdef _WIN32
  std::ranges::replace(value, '\\', '/');
#endif
  return value;
}

bool looks_like_remote(const std::string& target) {
  static constexpr std::array<std::string_view, 8> kPrefixes = {
    "https://github.com", "https://gitlab.com", "http://github.com",
    "http://gitlab.com",  "www.github.com",     "www.gitlab.com",
    "git@github.com",     "git@gitlab.com"};
  for (const auto prefix : kPrefixes)
    if (target.starts_with(prefix)) return true;
  return false;
}

fs::path lexically_clean(const fs::path& path) {
  fs::path result;
  for (const auto& component : path) {
    if (component == ".") continue;
    if (component == "..") {
      result = result.parent_path();
    } else {
      result /= component;
    }
  }
  return result;
}

std::optional<std::string> normalize_target(const std::string& invocation_path,
                                            const std::string& target) {
  if (looks_like_remote(target)) return target;
  fs::path base(target);
  if (base.is_relative()) base = fs::path(invocation_path) / base;
  std::error_code ec;
  fs::path canonical = fs::canonical(base, ec);
  if (!ec) return to_posix_string(canonical);
  return to_posix_string(lexically_clean(base));
}

std::vector<std::string> normalize_targets(
  const std::string& invocation_path, const std::vector<std::string>& targets) {
  std::vector<std::string> out;
  out.reserve(targets.size());
  for (const auto& target : targets) {
    if (auto normalized = normalize_target(invocation_path, target))
      out.push_back(std::move(*normalized));
  }
  std::ranges::sort(out);
  return out;
}

fs::path resolve_cache_dir(const std::string& invocation_path,
                           const std::optional<std::string>& cache_dir,
                           bool compat_complexipy) {
  if (cache_dir.has_value() && !cache_dir->empty()) return {*cache_dir};
  return fs::path(invocation_path) /
         compatibility::cache_dir_name(compat_complexipy);
}

bool write_atomic(const fs::path& path, const std::string& content) {
  std::string error;
  return atomic_write_file(path, content, error);
}

void write_support_file(const fs::path& path, const std::string& content) {
  std::error_code ec;
  if (fs::symlink_status(path, ec).type() != fs::file_type::not_found) return;
  write_atomic(path, content);
}

bool ensure_cache_dir(const fs::path& cache_dir, bool compat_complexipy) {
  std::error_code ec;
  fs::create_directories(cache_dir, ec);
  if (ec) return false;
  write_support_file(cache_dir / ".gitignore", "*\n");
  write_support_file(cache_dir / "CACHEDIR.TAG",
                     compatibility::cache_tag(compat_complexipy));
  write_support_file(cache_dir / "README.md",
                     compatibility::cache_readme(compat_complexipy));
  return true;
}

double now_seconds() {
  const auto now = std::chrono::system_clock::now();
  const auto seconds =
    std::chrono::duration_cast<std::chrono::duration<double>>(
      now.time_since_epoch());
  return seconds.count();
}

double entry_updated_at(const json& entry) {
  if (!entry.is_object() || !entry.contains("updated_at")) return 0.0;
  const auto& value = entry["updated_at"];
  if (value.is_boolean()) return 0.0;
  if (value.is_number()) return value.get<double>();
  if (value.is_string()) {
    try {
      return std::stod(value.get<std::string>());
    } catch (...) {
      return 0.0;
    }
  }
  return 0.0;
}

std::string string_field(const json& item, const char* key) {
  if (!item.is_object() || !item.contains(key)) return {};
  const auto& value = item[key];
  if (!value.is_string()) return {};
  return value.get<std::string>();
}

std::optional<unsigned int> parse_complexity_string(const json& value) {
  const std::string text = value.get<std::string>();
  if (text.empty()) return std::nullopt;
  std::size_t consumed = 0;
  try {
    const unsigned long long number = std::stoull(text, &consumed);
    if (consumed == text.size() && text.front() != '-')
      return static_cast<unsigned int>(number);
  } catch (...) {
    return std::nullopt;
  }
  return std::nullopt;
}

std::optional<unsigned int> parse_complexity_number(const json& value) {
  if (value.is_number_unsigned()) return value.get<unsigned int>();
  if (value.is_number_integer()) {
    const auto number = value.get<long long>();
    if (number >= 0) return static_cast<unsigned int>(number);
    return std::nullopt;
  }
  if (value.is_number_float()) {
    const double number = value.get<double>();
    if (number >= 0.0) return static_cast<unsigned int>(number);
    return std::nullopt;
  }
  return std::nullopt;
}

std::optional<unsigned int> parse_unsigned_complexity(const json& value) {
  if (value.is_boolean()) return std::nullopt;
  if (value.is_string()) return parse_complexity_string(value);
  return parse_complexity_number(value);
}

std::optional<PreviousFunctions> load_previous_map(const json& entry) {
  if (!entry.is_object() || !entry.contains("functions") ||
      !entry["functions"].is_array())
    return std::nullopt;
  PreviousFunctions mapping;
  for (const auto& item : entry["functions"]) {
    if (!item.is_object()) continue;
    const std::string path = string_field(item, "path");
    const std::string file_name = string_field(item, "file_name");
    const std::string function_name = string_field(item, "function_name");
    if (function_name.empty()) continue;
    if (!item.contains("complexity")) continue;
    const auto parsed = parse_unsigned_complexity(item["complexity"]);
    if (!parsed.has_value()) continue;
    mapping[{path, file_name, function_name}] = *parsed;
  }
  if (mapping.empty()) return std::nullopt;
  return mapping;
}

json collect_functions(const std::vector<FileComplexity>& files) {
  json functions = json::array();
  for (const auto& file : files) {
    for (const auto& function : file.functions) {
      json entry = json::object();
      entry["path"] = file.path;
      entry["file_name"] = file.file_name;
      entry["function_name"] = function.name;
      entry["complexity"] = function.complexity;
      functions.push_back(std::move(entry));
    }
  }
  return functions;
}

struct CacheStore {
  std::map<std::string, json> fields;
  std::map<std::string, json> entries;

  static CacheStore parse(const std::string& content) {
    CacheStore store;
    try {
      const json root = json::parse(content);
      if (!root.is_object() || !root.contains("entries") ||
          !root["entries"].is_object())
        return store;
      for (auto it = root.begin(); it != root.end(); ++it) {
        if (it.key() == "entries") {
          for (auto entry_it = it.value().begin(); entry_it != it.value().end();
               ++entry_it) {
            store.entries[entry_it.key()] = entry_it.value();
          }
        } else {
          store.fields[it.key()] = it.value();
        }
      }
    } catch (...) {
      return CacheStore{};
    }
    return store;
  }

  [[nodiscard]] std::optional<json> entry(const std::string& key) const {
    auto it = entries.find(key);
    if (it == entries.end()) return std::nullopt;
    return it->second;
  }

  void insert(const std::string& key, const json& value) {
    entries[key] = value;
  }

  [[nodiscard]] static std::size_t serialized_entry_size(const std::string& key,
                                                         const json& value) {
    return json(key).dump().size() + 1 + value.dump().size();
  }

  [[nodiscard]] static std::size_t entries_json_size(
    const std::map<std::string, json>& map) {
    std::size_t size = 2;
    bool first = true;
    for (const auto& [key, value] : map) {
      if (!first) ++size;
      first = false;
      size += serialized_entry_size(key, value);
    }
    return size;
  }

  [[nodiscard]] std::vector<std::pair<double, std::string>> ordered_for_prune()
    const {
    std::vector<std::pair<double, std::string>> order;
    order.reserve(entries.size());
    for (const auto& [key, value] : entries)
      order.emplace_back(entry_updated_at(value), key);
    std::ranges::sort(order, [](const auto& left, const auto& right) {
      if (left.first != right.first) return left.first > right.first;
      return left.second < right.second;
    });
    if (order.size() > kMaxCacheEntries) order.resize(kMaxCacheEntries);
    return order;
  }

  void include_keep_key(std::vector<std::pair<double, std::string>>& order,
                        const std::string& keep_key) const {
    const auto keep_it = entries.find(keep_key);
    if (keep_it == entries.end()) return;
    const bool present = std::ranges::any_of(
      order, [&](const auto& item) { return item.second == keep_key; });
    if (present) return;
    // ordered_for_prune caps the order at kMaxCacheEntries; drop the oldest
    // entry so forcing keep_key to the front keeps the same cap.
    if (order.size() >= kMaxCacheEntries) order.pop_back();
    order.insert(order.begin(), {entry_updated_at(keep_it->second), keep_key});
  }

  void prune(const std::string& keep_key, std::size_t max_bytes) {
    const std::string serialized = serialize();
    if (entries.size() <= kMaxCacheEntries && serialized.size() <= max_bytes)
      return;
    const std::size_t fixed_size =
      serialized.size() - entries_json_size(entries);
    auto order = ordered_for_prune();
    include_keep_key(order, keep_key);
    auto original = std::move(entries);
    entries.clear();
    std::size_t entries_size = 2;
    bool first = true;
    bool full = false;
    for (const auto& [stamp, key] : order) {
      (void)stamp;
      if (full && key != keep_key) continue;
      const auto it = original.find(key);
      if (it == original.end()) continue;
      const std::size_t item_size = serialized_entry_size(key, it->second);
      const std::size_t candidate =
        entries_size + (first ? 0u : 1u) + item_size;
      if (key != keep_key && fixed_size + candidate > max_bytes) {
        full = true;
        continue;
      }
      if (!first) ++entries_size;
      entries_size += item_size;
      first = false;
      entries.insert(original.extract(it));
    }
  }

  [[nodiscard]] std::string serialize() const {
    json entries_json = json::object();
    for (const auto& [key, value] : entries) entries_json[key] = value;
    std::map<std::string, std::string> raw_fields;
    for (const auto& [key, value] : fields) raw_fields[key] = value.dump();
    raw_fields["entries"] = entries_json.dump();
    std::string out = "{\n";
    bool first = true;
    for (const auto& [key, raw] : raw_fields) {
      if (!first) out += ",\n";
      first = false;
      out += "  " + json(key).dump() + ": " + raw;
    }
    out += "\n}";
    return out;
  }
};

std::uint64_t rotr64(std::uint64_t x, unsigned int n) {
  return (x >> n) | (x << (64u - n));
}

void blake2_mix(std::array<std::uint64_t, 16>& v, std::size_t a, std::size_t b,
                std::size_t c, std::size_t d, std::uint64_t x,
                std::uint64_t y) {
  v[a] = v[a] + v[b] + x;
  v[d] = rotr64(v[d] ^ v[a], 32);
  v[c] = v[c] + v[d];
  v[b] = rotr64(v[b] ^ v[c], 24);
  v[a] = v[a] + v[b] + y;
  v[d] = rotr64(v[d] ^ v[a], 16);
  v[c] = v[c] + v[d];
  v[b] = rotr64(v[b] ^ v[c], 63);
}

void blake2_rounds(std::array<std::uint64_t, 16>& v,
                   const std::array<std::uint64_t, 16>& m,
                   const std::array<std::uint64_t, 192>& sigma) {
  for (std::size_t r = 0; r < 12; ++r) {
    const auto* s = &sigma[r * 16];
    blake2_mix(v, 0, 4, 8, 12, m[s[0]], m[s[1]]);
    blake2_mix(v, 1, 5, 9, 13, m[s[2]], m[s[3]]);
    blake2_mix(v, 2, 6, 10, 14, m[s[4]], m[s[5]]);
    blake2_mix(v, 3, 7, 11, 15, m[s[6]], m[s[7]]);
    blake2_mix(v, 0, 5, 10, 15, m[s[8]], m[s[9]]);
    blake2_mix(v, 1, 6, 11, 12, m[s[10]], m[s[11]]);
    blake2_mix(v, 2, 7, 8, 13, m[s[12]], m[s[13]]);
    blake2_mix(v, 3, 4, 9, 14, m[s[14]], m[s[15]]);
  }
}

std::array<std::uint64_t, 16> blake2_message_block(
  const std::vector<std::uint8_t>& block) {
  std::array<std::uint64_t, 16> m{};
  for (std::size_t i = 0; i < 16; ++i) {
    std::uint64_t word = 0;
    for (std::size_t b = 0; b < 8; ++b) {
      word |= static_cast<std::uint64_t>(block[i * 8 + b]) << (8u * b);
    }
    m[i] = word;
  }
  return m;
}

void blake2_compress(std::array<std::uint64_t, 8>& h,
                     const std::array<std::uint64_t, 16>& m,
                     std::uint64_t count_low, std::uint64_t count_high,
                     bool last, const std::array<std::uint64_t, 8>& iv,
                     const std::array<std::uint64_t, 192>& sigma) {
  std::array<std::uint64_t, 16> v{};
  for (std::size_t i = 0; i < 8; ++i) v[i] = h[i];
  for (std::size_t i = 0; i < 8; ++i) v[i + 8] = iv[i];
  v[12] ^= count_low;
  v[13] ^= count_high;
  if (last) v[14] = ~v[14];
  blake2_rounds(v, m, sigma);
  for (std::size_t i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
}

void blake2_process_data(std::array<std::uint64_t, 8>& h,
                         const std::vector<std::uint8_t>& data,
                         const std::array<std::uint64_t, 8>& iv,
                         const std::array<std::uint64_t, 192>& sigma) {
  std::vector<std::uint8_t> block(128, 0);
  std::size_t offset = 0;
  std::uint64_t counter_low = 0;
  std::uint64_t counter_high = 0;
  while (offset < data.size()) {
    const std::size_t take = std::min<std::size_t>(128, data.size() - offset);
    std::ranges::fill(block, 0);
    std::copy(data.begin() + static_cast<std::ptrdiff_t>(offset),
              data.begin() + static_cast<std::ptrdiff_t>(offset + take),
              block.begin());
    offset += take;
    const bool last = offset >= data.size();
    if (!last) {
      counter_low += 128;
      if (counter_low == 0) ++counter_high;
    }
    const auto m = blake2_message_block(block);
    const std::uint64_t count = last ? counter_low + take : counter_low;
    blake2_compress(h, m, count, counter_high, last, iv, sigma);
  }
}

std::string blake2_digest_hex(const std::array<std::uint64_t, 8>& h) {
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  out.reserve(32);
  for (std::size_t i = 0; i < 16; ++i) {
    const std::uint64_t word = h[i / 8];
    const auto shift = static_cast<unsigned>((i % 8) * 8);
    const auto byte = (word >> shift) & 0xffu;
    out.push_back(kHex[(byte >> 4u) & 0xfu]);
    out.push_back(kHex[byte & 0xfu]);
  }
  return out;
}

std::string hash_targets(const std::string& joined) {
  static constexpr std::array<std::uint64_t, 8> kIv = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL,
    0xa54ff53a5f1d36f1ULL, 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
    0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
  static constexpr std::array<std::uint64_t, 192> kSigma = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 14, 10,
    4,  8,  9,  15, 13, 6,  1,  12, 0,  2,  11, 7,  5,  3,  11, 8,  12, 0,
    5,  2,  15, 13, 10, 14, 3,  6,  7,  1,  9,  4,  7,  9,  3,  1,  13, 12,
    11, 14, 2,  6,  5,  10, 4,  0,  15, 8,  9,  0,  5,  7,  2,  4,  10, 15,
    14, 1,  11, 12, 6,  8,  3,  13, 2,  12, 6,  10, 0,  11, 8,  3,  4,  13,
    7,  5,  15, 14, 1,  9,  12, 5,  1,  15, 14, 13, 4,  10, 0,  7,  6,  3,
    9,  2,  8,  11, 13, 11, 7,  14, 12, 1,  3,  9,  5,  0,  15, 4,  8,  6,
    2,  10, 6,  15, 14, 9,  11, 3,  0,  8,  12, 2,  13, 7,  1,  4,  10, 5,
    10, 2,  8,  4,  7,  6,  1,  5,  15, 11, 9,  14, 3,  12, 13, 0,  0,  1,
    2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 14, 10, 4,  8,
    9,  15, 13, 6,  1,  12, 0,  2,  11, 7,  5,  3};

  std::vector<std::uint8_t> data(joined.begin(), joined.end());
  std::array<std::uint64_t, 8> h = kIv;
  h[0] ^= 0x01010000u ^ 16u;
  if (data.empty()) {
    const std::array<std::uint64_t, 16> m{};
    blake2_compress(h, m, 0, 0, true, kIv, kSigma);
  } else {
    blake2_process_data(h, data, kIv, kSigma);
  }
  return blake2_digest_hex(h);
}

std::string join_targets(const std::vector<std::string>& targets) {
  std::string joined;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    if (i > 0) joined += "||";
    joined += targets[i];
  }
  return joined;
}

json targets_to_json(const std::vector<std::string>& targets) {
  json array = json::array();
  for (const auto& target : targets) array.push_back(target);
  return array;
}

bool cache_paths_safe(const std::string& invocation_path,
                      const std::optional<std::string>& cache_dir,
                      const fs::path& cache_dir_path,
                      const fs::path& cache_file) {
  if (!path_utils::is_within_canonical(cache_dir_path, cache_file))
    return false;
  if (!cache_dir.has_value() &&
      !path_utils::is_within_canonical(fs::path(invocation_path), cache_file))
    return false;
  return true;
}

void read_bounded_file(const fs::path& cache_file, std::string& content) {
  std::error_code ec;
  const auto size = fs::file_size(cache_file, ec);
  if (ec || size > kMaxCacheBytes) return;
  std::ifstream in(cache_file, std::ios::binary);
  if (!in.is_open()) return;
  content.resize(static_cast<std::size_t>(size));
  if (size == 0) return;
  in.read(content.data(), static_cast<std::streamsize>(size));
  content.resize(static_cast<std::size_t>(in.gcount()));
}

bool read_cache_content(const fs::path& cache_file, std::string& content) {
  std::error_code ec;
  const auto status = fs::status(cache_file, ec);
  if (!ec && fs::exists(status)) {
    if (!fs::is_regular_file(status)) return false;
    read_bounded_file(cache_file, content);
    return true;
  }
  if (!ec) {
    const auto symlink_status = fs::symlink_status(cache_file, ec);
    if (!ec && fs::is_symlink(symlink_status)) return false;
  }
  return true;
}

bool entry_unchanged(const std::optional<json>& previous_entry,
                     const json& targets_json, const json& functions_json) {
  if (!previous_entry.has_value() || !previous_entry->is_object()) return false;
  return previous_entry->contains("targets") &&
         (*previous_entry)["targets"] == targets_json &&
         previous_entry->contains("functions") &&
         (*previous_entry)["functions"] == functions_json;
}

json make_cache_entry(const json& targets_json, const json& functions_json) {
  json entry = json::object();
  entry["targets"] = targets_json;
  entry["functions"] = functions_json;
  entry["updated_at"] = now_seconds();
  return entry;
}

struct JsonSpan {
  std::size_t begin{0};
  std::size_t end{0};
};

struct StoreMember {
  std::string key;
  JsonSpan key_span;
  JsonSpan value;
};

struct StoreScan {
  bool valid{false};
  JsonSpan entries;
  std::vector<StoreMember> members;
};

bool json_char_at(const std::string& text, std::size_t pos, char expected) {
  return pos < text.size() && text[pos] == expected;
}

bool is_json_space_char(char c) {
  switch (c) {
    case ' ':
    case '\t':
    case '\n':
    case '\r':
      return true;
    default:
      return false;
  }
}

void skip_json_space(const std::string& text, std::size_t& pos) {
  while (pos < text.size() && is_json_space_char(text[pos])) ++pos;
}

bool expect_json_char(const std::string& text, std::size_t& pos,
                      char expected) {
  skip_json_space(text, pos);
  if (!json_char_at(text, pos, expected)) return false;
  ++pos;
  return true;
}

bool is_hex_digit(char c) {
  if (c >= '0' && c <= '9') return true;
  if (c >= 'a' && c <= 'f') return true;
  return c >= 'A' && c <= 'F';
}

bool scan_json_escape(const std::string& text, std::size_t& pos) {
  const char esc = text[pos];
  ++pos;
  if (esc == 'u') {
    if (pos + 4 > text.size()) return false;
    for (std::size_t i = 0; i < 4; ++i)
      if (!is_hex_digit(text[pos + i])) return false;
    pos += 4;
    return true;
  }
  switch (esc) {
    case '"':
    case '\\':
    case '/':
    case 'b':
    case 'f':
    case 'n':
    case 'r':
    case 't':
      return true;
    default:
      return false;
  }
}

bool scan_json_string(const std::string& text, std::size_t& pos) {
  if (!json_char_at(text, pos, '"')) return false;
  ++pos;
  while (pos < text.size()) {
    const auto ch = static_cast<unsigned char>(text[pos]);
    if (ch == '"') {
      ++pos;
      return true;
    }
    if (ch < 0x20) return false;
    if (ch != '\\') {
      ++pos;
      continue;
    }
    ++pos;
    if (pos >= text.size()) return false;
    if (!scan_json_escape(text, pos)) return false;
  }
  return false;
}

enum class JsonItemEnd : std::uint8_t { More, Done, Invalid };

JsonItemEnd consume_json_item_end(const std::string& text, std::size_t& pos,
                                  char close) {
  skip_json_space(text, pos);
  if (json_char_at(text, pos, close)) {
    ++pos;
    return JsonItemEnd::Done;
  }
  if (!json_char_at(text, pos, ',')) return JsonItemEnd::Invalid;
  ++pos;
  return JsonItemEnd::More;
}

bool scan_json_word(const std::string& text, std::size_t& pos,
                    std::string_view word) {
  if (pos + word.size() > text.size()) return false;
  if (text.compare(pos, word.size(), word) != 0) return false;
  pos += word.size();
  return true;
}

bool scan_json_digits(const std::string& text, std::size_t& pos) {
  const std::size_t start = pos;
  while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
  return pos > start;
}

bool scan_json_number(const std::string& text, std::size_t& pos) {
  if (json_char_at(text, pos, '-')) ++pos;
  if (json_char_at(text, pos, '0')) {
    ++pos;
  } else if (!scan_json_digits(text, pos)) {
    return false;
  }
  if (json_char_at(text, pos, '.')) {
    ++pos;
    if (!scan_json_digits(text, pos)) return false;
  }
  if (json_char_at(text, pos, 'e') || json_char_at(text, pos, 'E')) {
    ++pos;
    if (json_char_at(text, pos, '+') || json_char_at(text, pos, '-')) ++pos;
    if (!scan_json_digits(text, pos)) return false;
  }
  return true;
}

bool scan_json_primitive(const std::string& text, std::size_t& pos) {
  if (scan_json_word(text, pos, "true")) return true;
  if (scan_json_word(text, pos, "false")) return true;
  if (scan_json_word(text, pos, "null")) return true;
  return scan_json_number(text, pos);
}

constexpr int kMaxJsonScanDepth = 64;

bool skip_json_value(const std::string& text, std::size_t& pos, int depth);

bool scan_object_entry(const std::string& text, std::size_t& pos, int depth) {
  skip_json_space(text, pos);
  if (!scan_json_string(text, pos)) return false;
  if (!expect_json_char(text, pos, ':')) return false;
  return skip_json_value(text, pos, depth + 1);
}

bool scan_json_object(const std::string& text, std::size_t& pos, int depth) {
  if (depth > kMaxJsonScanDepth) return false;
  ++pos;
  skip_json_space(text, pos);
  if (json_char_at(text, pos, '}')) {
    ++pos;
    return true;
  }
  while (true) {
    if (!scan_object_entry(text, pos, depth)) return false;
    const JsonItemEnd end = consume_json_item_end(text, pos, '}');
    if (end == JsonItemEnd::Done) return true;
    if (end == JsonItemEnd::Invalid) return false;
  }
}

bool scan_json_array(const std::string& text, std::size_t& pos, int depth) {
  if (depth > kMaxJsonScanDepth) return false;
  ++pos;
  skip_json_space(text, pos);
  if (json_char_at(text, pos, ']')) {
    ++pos;
    return true;
  }
  while (true) {
    if (!skip_json_value(text, pos, depth + 1)) return false;
    const JsonItemEnd end = consume_json_item_end(text, pos, ']');
    if (end == JsonItemEnd::Done) return true;
    if (end == JsonItemEnd::Invalid) return false;
  }
}

bool skip_json_value(const std::string& text, std::size_t& pos, int depth) {
  skip_json_space(text, pos);
  if (pos >= text.size()) return false;
  const char c = text[pos];
  if (c == '"') return scan_json_string(text, pos);
  if (c == '{') return scan_json_object(text, pos, depth);
  if (c == '[') return scan_json_array(text, pos, depth);
  return scan_json_primitive(text, pos);
}

std::optional<std::string> scan_json_key(const std::string& text,
                                         std::size_t& pos) {
  const std::size_t begin = pos;
  if (!scan_json_string(text, pos)) return std::nullopt;
  try {
    return json::parse(text.substr(begin, pos - begin)).get<std::string>();
  } catch (...) {
    return std::nullopt;
  }
}

bool has_store_member(const StoreScan& scan, const std::string& key) {
  for (const auto& member : scan.members)
    if (member.key == key) return true;
  return false;
}

bool scan_entries_member(const std::string& text, std::size_t& pos,
                         StoreMember& member) {
  skip_json_space(text, pos);
  const std::size_t key_begin = pos;
  auto key = scan_json_key(text, pos);
  if (!key.has_value()) return false;
  const std::size_t key_end = pos;
  if (!expect_json_char(text, pos, ':')) return false;
  skip_json_space(text, pos);
  const std::size_t begin = pos;
  if (!skip_json_value(text, pos, 0)) return false;
  member = StoreMember{.key = std::move(*key),
                       .key_span = JsonSpan{.begin = key_begin, .end = key_end},
                       .value = JsonSpan{.begin = begin, .end = pos}};
  return true;
}

bool scan_entries_object(const std::string& text, std::size_t& pos,
                         StoreScan& scan) {
  if (!json_char_at(text, pos, '{')) return false;
  scan.entries.begin = pos;
  ++pos;
  skip_json_space(text, pos);
  if (json_char_at(text, pos, '}')) {
    ++pos;
    scan.entries.end = pos;
    return true;
  }
  while (true) {
    StoreMember member;
    if (!scan_entries_member(text, pos, member)) return false;
    if (has_store_member(scan, member.key)) return false;
    scan.members.push_back(std::move(member));
    const JsonItemEnd end = consume_json_item_end(text, pos, '}');
    if (end == JsonItemEnd::Done) {
      scan.entries.end = pos;
      return true;
    }
    if (end == JsonItemEnd::Invalid) return false;
  }
}

bool record_json_key(std::vector<std::string>& keys, const std::string& key) {
  if (std::ranges::find(keys, key) != keys.end()) return false;
  keys.push_back(key);
  return true;
}

bool scan_top_level_member(const std::string& text, std::size_t& pos,
                           StoreScan& scan, bool& has_entries,
                           std::vector<std::string>& keys) {
  skip_json_space(text, pos);
  auto key = scan_json_key(text, pos);
  if (!key.has_value()) return false;
  if (!record_json_key(keys, *key)) return false;
  if (!expect_json_char(text, pos, ':')) return false;
  skip_json_space(text, pos);
  if (*key != "entries") return skip_json_value(text, pos, 0);
  if (!scan_entries_object(text, pos, scan)) return false;
  has_entries = true;
  return true;
}

JsonItemEnd consume_top_level_member(const std::string& text, std::size_t& pos,
                                     StoreScan& scan, bool& has_entries,
                                     std::vector<std::string>& keys) {
  if (!scan_top_level_member(text, pos, scan, has_entries, keys))
    return JsonItemEnd::Invalid;
  return consume_json_item_end(text, pos, '}');
}

// The scanner checks JSON grammar but treats string bytes as opaque: it does
// not validate UTF-8, surrogate pairs, or floating-point range. Cognity is the
// only writer of this store, so these edge cases only arrive through external
// edits and are preserved rather than repaired.
StoreScan scan_store(const std::string& text) {
  StoreScan scan;
  std::size_t pos = 0;
  skip_json_space(text, pos);
  if (!json_char_at(text, pos, '{')) return StoreScan{};
  ++pos;
  skip_json_space(text, pos);
  if (json_char_at(text, pos, '}')) return StoreScan{};
  bool has_entries = false;
  std::vector<std::string> keys;
  while (true) {
    const JsonItemEnd end =
      consume_top_level_member(text, pos, scan, has_entries, keys);
    if (end == JsonItemEnd::Done) break;
    if (end == JsonItemEnd::Invalid) return StoreScan{};
  }
  skip_json_space(text, pos);
  if (pos != text.size()) return StoreScan{};
  if (!has_entries) return StoreScan{};
  scan.valid = true;
  return scan;
}

std::optional<json> parse_store_entry(const std::string& text, JsonSpan span) {
  try {
    return json::parse(text.substr(span.begin, span.end - span.begin));
  } catch (...) {
    return std::nullopt;
  }
}

const StoreMember* find_store_member(const StoreScan& scan,
                                     const std::string& key) {
  for (const auto& member : scan.members)
    if (member.key == key) return &member;
  return nullptr;
}

bool json_string_field(const json& item, const char* key,
                       const std::string& expected) {
  const auto it = item.find(key);
  return it != item.end() && it->is_string() &&
         it->get<std::string>() == expected;
}

bool complexity_matches(const json& value, unsigned int complexity) {
  const auto expected = static_cast<unsigned long long>(complexity);
  if (value.is_number_unsigned())
    return value.get<unsigned long long>() == expected;
  if (value.is_number_integer()) {
    const auto number = value.get<long long>();
    if (number < 0) return false;
    return std::cmp_equal(number, expected);
  }
  return value.is_number_float() &&
         value.get<double>() == static_cast<double>(complexity);
}

bool function_item_matches(const json& item, const FileComplexity& file,
                           const FunctionComplexity& function) {
  if (!item.is_object() || item.size() != 4) return false;
  if (!json_string_field(item, "path", file.path)) return false;
  if (!json_string_field(item, "file_name", file.file_name)) return false;
  if (!json_string_field(item, "function_name", function.name)) return false;
  const auto it = item.find("complexity");
  return it != item.end() && complexity_matches(*it, function.complexity);
}

bool targets_match(const json& entry, const std::vector<std::string>& targets) {
  const auto it = entry.find("targets");
  if (it == entry.end() || !it->is_array() || it->size() != targets.size())
    return false;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    if (!(*it)[i].is_string() || (*it)[i].get<std::string>() != targets[i])
      return false;
  }
  return true;
}

bool functions_match(const json& entry,
                     const std::vector<FileComplexity>& files) {
  const auto it = entry.find("functions");
  if (it == entry.end() || !it->is_array()) return false;
  std::size_t index = 0;
  for (const auto& file : files) {
    for (const auto& function : file.functions) {
      if (index >= it->size()) return false;
      if (!function_item_matches((*it)[index], file, function)) return false;
      ++index;
    }
  }
  return index == it->size();
}

bool entry_matches(const json& entry, const std::vector<std::string>& targets,
                   const std::vector<FileComplexity>& files) {
  return entry.is_object() && targets_match(entry, targets) &&
         functions_match(entry, files);
}

std::optional<std::string> updated_store_text(const std::string& content,
                                              const StoreScan& scan,
                                              const StoreMember* member,
                                              const std::string& cache_key,
                                              const json& targets_json,
                                              const json& functions_json) {
  const json entry = make_cache_entry(targets_json, functions_json);
  const std::string entry_text = entry.dump();
  const std::size_t entry_count =
    scan.members.size() + (member == nullptr ? 1u : 0u);
  if (entry_count > kMaxCacheEntries) return std::nullopt;
  if (member != nullptr) {
    const auto length = member->value.end - member->value.begin;
    if (content.size() - length + entry_text.size() > kMaxCacheBytes)
      return std::nullopt;
    std::string updated = content;
    updated.replace(member->value.begin, length, entry_text);
    return updated;
  }
  const std::string packed = json(cache_key).dump() + ":" + entry_text;
  const StoreMember* next = nullptr;
  for (const auto& candidate : scan.members) {
    if (candidate.key > cache_key) {
      next = &candidate;
      break;
    }
  }
  std::string insertion = packed;
  std::size_t insert_at = scan.entries.end - 1;
  if (next != nullptr) {
    insertion.push_back(',');
    insert_at = next->key_span.begin;
  } else if (!scan.members.empty()) {
    insertion.insert(0, ",");
  }
  if (content.size() + insertion.size() > kMaxCacheBytes) return std::nullopt;
  std::string updated = content;
  updated.insert(insert_at, insertion);
  return updated;
}

std::optional<PreviousFunctions> store_via_dom(
  const fs::path& cache_file, const std::string& content,
  const std::string& cache_key, const std::vector<std::string>& normalized,
  const std::vector<FileComplexity>& files) {
  CacheStore store = CacheStore::parse(content);
  const auto previous_entry = store.entry(cache_key);
  std::optional<PreviousFunctions> previous_map;
  if (previous_entry.has_value())
    previous_map = load_previous_map(*previous_entry);
  const json targets_json = targets_to_json(normalized);
  const json functions_json = collect_functions(files);
  if (!entry_unchanged(previous_entry, targets_json, functions_json)) {
    store.insert(cache_key, make_cache_entry(targets_json, functions_json));
    store.prune(cache_key, kMaxCacheBytes);
    write_atomic(cache_file, store.serialize());
  }
  return previous_map;
}

}  // namespace

std::string blake2b_128_hex(const std::string& input) {
  return hash_targets(input);
}

std::optional<PreviousFunctions> remember_previous_functions(
  const std::string& invocation_path, const std::vector<std::string>& targets,
  const std::vector<FileComplexity>& files,
  const std::optional<std::string>& cache_dir, bool compat_complexipy) {
  const auto normalized = normalize_targets(invocation_path, targets);
  if (normalized.empty()) return std::nullopt;
  const std::string cache_key = hash_targets(join_targets(normalized));
  const fs::path cache_dir_path =
    resolve_cache_dir(invocation_path, cache_dir, compat_complexipy);
  const fs::path cache_file =
    cache_dir_path / kCacheValuesDir / kFunctionsCacheKey;
  if (!cache_paths_safe(invocation_path, cache_dir, cache_dir_path, cache_file))
    return std::nullopt;
  if (!ensure_cache_dir(cache_dir_path, compat_complexipy)) return std::nullopt;
  std::string content;
  if (!read_cache_content(cache_file, content)) return std::nullopt;

  const StoreScan scan = scan_store(content);
  if (!scan.valid)
    return store_via_dom(cache_file, content, cache_key, normalized, files);
  const StoreMember* member = find_store_member(scan, cache_key);
  std::optional<json> previous_entry;
  if (member != nullptr)
    previous_entry = parse_store_entry(content, member->value);
  std::optional<PreviousFunctions> previous_map;
  if (previous_entry.has_value())
    previous_map = load_previous_map(*previous_entry);
  if (previous_entry.has_value() &&
      entry_matches(*previous_entry, normalized, files))
    return previous_map;
  const auto updated =
    updated_store_text(content, scan, member, cache_key,
                       targets_to_json(normalized), collect_functions(files));
  if (!updated.has_value())
    return store_via_dom(cache_file, content, cache_key, normalized, files);
  write_atomic(cache_file, *updated);
  return previous_map;
}
