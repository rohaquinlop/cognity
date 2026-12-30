#ifndef CACHE_STORE_H
#define CACHE_STORE_H

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

inline constexpr std::size_t kMaxCacheEntries = 64;
inline constexpr std::size_t kMaxCacheBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;

inline double entry_updated_at(const json& entry) {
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
      if (first) {
        entries_size += item_size;
      } else {
        entries_size += item_size + 1;
      }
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

#endif
