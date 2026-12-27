#ifndef FIX_ENGINE_H
#define FIX_ENGINE_H

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "./refactor_rules.h"

enum class FixSkipReason : std::uint8_t {
  NotFixable,
  Overlap,
  ParseFailure,
};

struct AppliedFix {
  std::string rule_id;
  std::string title;
  unsigned int line_start{0};
  unsigned int line_end{0};
  std::string replacement;
  std::vector<CodeInsertion> insertions;
  unsigned int reduction{0};
  bool reduction_is_measured{false};
};

struct SkippedFix {
  std::string rule_id;
  unsigned int line_start{0};
  unsigned int line_end{0};
  FixSkipReason reason{FixSkipReason::NotFixable};
};

struct FixReport {
  std::string patched;
  std::vector<AppliedFix> applied;
  std::vector<SkippedFix> skipped;
};

[[nodiscard]] bool plan_is_fixable(const RefactorPlan& plan);

using SourceValidator = std::function<bool(const std::string&)>;

[[nodiscard]] FixReport apply_fixes(const std::string& source,
                                    const std::vector<RefactorPlan>& plans,
                                    const SourceValidator& validator);

// Applies fixes to raw source bytes while plans were built from the parse-ready
// normalized text. The decoded and normalized sources must describe the same
// raw source. Replacement and insertion text keep the raw encoding and restore
// syntax that Python grammar normalization rewrote.
[[nodiscard]] FixReport apply_fixes_to_raw_source(
  const std::string& raw_source, const std::string& decoded_source,
  const std::string& normalized_source, Language lang,
  const std::vector<RefactorPlan>& plans, const SourceValidator& validator);

// Maps lines of text produced by later fix passes back to the lines of the
// file before the fix run.
class LineMap {
 public:
  explicit LineMap(unsigned int line_count = 0);

  void register_fix(unsigned int line_start, unsigned int line_end,
                    unsigned int new_line_count);
  void register_edit(unsigned int line_start, unsigned int removed,
                     unsigned int added);
  [[nodiscard]] std::pair<unsigned int, unsigned int> original_span(
    unsigned int line_start, unsigned int line_end) const;

 private:
  struct Segment {
    unsigned int current_start{1};
    unsigned int current_len{0};
    unsigned int original_start{1};
    unsigned int original_end{0};
    bool coarse{false};
  };
  std::vector<Segment> segments_;
};

[[nodiscard]] std::string format_fix_diff(const std::string& path,
                                          const std::string& source,
                                          const FixReport& report,
                                          bool colored);
[[nodiscard]] std::string format_fix_summary(const std::string& path,
                                             const FixReport& report,
                                             bool colored, const LineMap& map);
[[nodiscard]] std::string fix_pass_label(unsigned int pass, bool colored);
[[nodiscard]] std::string_view no_fixes_output();
[[nodiscard]] unsigned int line_count_of(const std::string& text);
[[nodiscard]] std::string_view line_ending_of(const std::string& source);

// Reads a file `--fix` may rewrite: a regular file, not a symlink, inside the
// invocation root. Returns raw bytes in `content`.
[[nodiscard]] bool read_fix_target_file(const std::string& path,
                                        const std::string& root,
                                        std::string& content,
                                        std::string& error);

// Replaces `path` with `patched` only when it is a regular non-symlink file
// inside `root` and still holds `original`. The write goes through a temporary
// file in the same directory and a rename, keeping the permission bits.
[[nodiscard]] bool write_fix_target_file(const std::string& path,
                                         const std::string& root,
                                         const std::string& original,
                                         const std::string& patched,
                                         std::string& error);

#endif
