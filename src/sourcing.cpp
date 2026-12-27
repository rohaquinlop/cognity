#include "../include/sourcing.h"

void collect_source_files(const std::vector<std::string>& inputs,
                          const std::vector<Language>& filter,
                          const std::vector<std::string>& excludes,
                          std::vector<std::string>& out, bool force_exclude,
                          SourcingReport* report, bool collect_ignored_files) {
  sourcing::collect_source_files_impl(inputs, filter, excludes, out,
                                      force_exclude, report,
                                      collect_ignored_files);
}

std::vector<std::string> without_excluded_explicit_files(
  const std::vector<std::string>& inputs,
  const std::vector<std::string>& excludes,
  const std::string& invocation_path) {
  if (excludes.empty()) return inputs;
  using namespace sourcing::detail;
  ExcludeMatcher matcher(excludes);
  const Path anchor = canonical_path(
    Path(invocation_path.empty() ? std::string(".") : invocation_path));
  std::vector<std::string> out;
  out.reserve(inputs.size());
  for (const auto& input : inputs) {
    const Path file(input);
    std::error_code ec;
    if (std::filesystem::is_directory(file, ec) && !ec) {
      out.push_back(input);
      continue;
    }
    if (matcher.matches(canonical_path(file), anchor)) continue;
    out.push_back(input);
  }
  return out;
}
