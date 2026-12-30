#ifndef IGNORE_STACK_CACHE_H
#define IGNORE_STACK_CACHE_H

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "./gitignore.h"

class IgnoreStackCache {
 public:
  using Loader = std::function<std::vector<ignore::RulesFile>(
    const std::filesystem::path& directory,
    const std::filesystem::path& relative_parent)>;

  explicit IgnoreStackCache(Loader loader) : loader_(std::move(loader)) {}

  [[nodiscard]] const std::vector<ignore::RulesFile>& get(
    const std::filesystem::path& directory,
    const std::filesystem::path& relative_parent) const {
    const Key key{path_key(directory), path_key(relative_parent)};
    auto it = cache_.find(key);
    if (it == cache_.end()) {
      it = cache_.emplace(key, loader_(directory, relative_parent)).first;
    }
    return it->second;
  }

 private:
  using Key = std::pair<std::string, std::string>;

  [[nodiscard]] static std::string path_key(const std::filesystem::path& path) {
    std::string value = path.generic_string();
    std::ranges::replace(value, '\\', '/');
    return value;
  }

  Loader loader_;
  mutable std::map<Key, std::vector<ignore::RulesFile>> cache_;
};

#endif
