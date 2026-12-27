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
