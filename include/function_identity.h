#ifndef FUNCTION_IDENTITY_H
#define FUNCTION_IDENTITY_H

#include <algorithm>
#include <numeric>
#include <string>
#include <unordered_map>
#include <vector>

#include "./cognitive_complexity.h"

namespace identity {

// One key per function, in input order: its qualified name, then `#N` for the
// N-th function with that name in source order. Duplicate names such as a
// property getter and setter never share a key.
inline std::vector<std::string> function_keys(
  const std::vector<FunctionComplexity>& functions) {
  std::vector<std::size_t> order(functions.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
    return functions[a].row < functions[b].row;
  });
  std::vector<std::string> keys(functions.size());
  std::unordered_map<std::string, std::size_t> seen;
  for (std::size_t index : order) {
    const std::string& name = functions[index].name;
    std::size_t ordinal = ++seen[name];
    keys[index] = ordinal == 1 ? name : name + "#" + std::to_string(ordinal);
  }
  return keys;
}

}  // namespace identity

#endif
