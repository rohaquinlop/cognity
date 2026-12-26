#include "../include/sourcing.h"

void collect_source_files(const std::vector<std::string>& inputs,
                          const std::vector<Language>& filter,
                          const std::vector<std::string>& excludes,
                          std::vector<std::string>& out) {
  sourcing::collect_source_files_impl(inputs, filter, excludes, out);
}
