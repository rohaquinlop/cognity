#include "../include/diff.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../include/output.h"

namespace {

std::size_t display_width(const std::string& value) {
  std::size_t width = 0;
  for (std::size_t i = 0; i < value.size();) {
    const auto byte = static_cast<unsigned char>(value[i]);
    if (byte < 0x80u) {
      ++width;
      ++i;
    } else if ((byte & 0xe0u) == 0xc0u) {
      i += 2;
      ++width;
    } else if ((byte & 0xf0u) == 0xe0u) {
      i += 3;
      ++width;
    } else if ((byte & 0xf8u) == 0xf0u) {
      i += 4;
      ++width;
    } else {
      ++i;
      ++width;
    }
  }
  return width;
}

std::string pad_right(const std::string& value, std::size_t width) {
  const std::size_t current = display_width(value);
  if (current >= width) return value;
  return value + std::string(width - current, ' ');
}

std::string rule_line_impl(const std::string& title, bool use_unicode) {
  constexpr std::size_t kWidth = 80;
  const std::string dash = report::console_glyph(
    use_unicode, report::kRuleDashUnicode, report::kRuleDashAscii);
  auto dashes = [&](std::size_t count) {
    std::string out;
    out.reserve(count * dash.size());
    for (std::size_t i = 0; i < count; ++i) out += dash;
    return out;
  };
  const std::size_t title_width = display_width(title);
  if (kWidth < 4) return dashes(kWidth);
  const std::size_t side =
    kWidth > title_width ? (kWidth - title_width) / 2 : 0;
  const std::size_t left = side > 0 ? side - 1 : 0;
  const std::size_t remaining =
    kWidth > left + title_width + 2 ? kWidth - left - title_width - 2 : 0;
  const std::size_t right = std::min(side + 1, remaining);
  std::string line = dashes(left) + " " + title + " " + dashes(right);
  if (display_width(line) < kWidth)
    line += std::string(kWidth - display_width(line), ' ');
  return line;
}

std::string format_delta(long long delta) {
  if (delta > 0) return "+" + std::to_string(delta);
  return std::to_string(delta);
}

std::string format_change_with_arrow(const DiffEntry& entry,
                                     const std::string& arrow) {
  switch (entry.status()) {
    case DiffStatus::New:
      return std::to_string(entry.new_complexity.value_or(0)) + "  (new)";
    case DiffStatus::Removed:
      return std::to_string(entry.old_complexity.value_or(0)) + "  (removed)";
    case DiffStatus::Regressed:
    case DiffStatus::Improved:
      return std::to_string(entry.old_complexity.value_or(0)) + " " + arrow +
             " " + std::to_string(entry.new_complexity.value_or(0)) + "  (" +
             format_delta(entry.delta()) + ")";
    case DiffStatus::Unchanged:
      return std::to_string(entry.old_complexity.value_or(0)) + " " + arrow +
             " " + std::to_string(entry.new_complexity.value_or(0)) + "  (" +
             std::to_string(entry.delta()) + ")";
  }
  return {};
}

std::string_view status_text(DiffStatus status) {
  switch (status) {
    case DiffStatus::Regressed:
      return "REGRESSED";
    case DiffStatus::Improved:
      return "IMPROVED";
    case DiffStatus::New:
      return "NEW";
    case DiffStatus::Removed:
      return "REMOVED";
    case DiffStatus::Unchanged:
      return "UNCHANGED";
  }
  return {};
}

std::string entry_location(const DiffEntry& entry) {
  return report::escape_controls(entry.file_path) +
         "::" + report::escape_controls(entry.func_name);
}

void update_table_widths(std::vector<std::size_t>& widths,
                         const std::vector<std::string>& row) {
  for (std::size_t c = 0; c < widths.size() && c < row.size(); ++c)
    widths[c] = std::max(widths[c], display_width(row[c]));
}

std::vector<std::size_t> table_widths(
  const std::vector<std::string>& headers,
  const std::vector<std::vector<std::string>>& rows) {
  std::vector<std::size_t> widths(headers.size());
  for (std::size_t c = 0; c < headers.size(); ++c)
    widths[c] = display_width(headers[c]);
  for (const auto& row : rows) update_table_widths(widths, row);
  return widths;
}

std::string table_border(const std::vector<std::size_t>& widths, char edge,
                         char join, char fill) {
  std::string out;
  out.push_back(edge);
  for (std::size_t c = 0; c < widths.size(); ++c) {
    if (c > 0) out.push_back(join);
    out.append(widths[c] + 2, fill);
  }
  out.push_back(edge);
  return out;
}

std::string table_row_line(const std::vector<std::size_t>& widths,
                           const std::vector<std::string>& cells) {
  std::string out = "|";
  for (std::size_t c = 0; c < widths.size(); ++c) {
    out.push_back(' ');
    out += pad_right(c < cells.size() ? cells[c] : std::string(), widths[c]);
    out += " |";
  }
  return out;
}

std::size_t table_inner_width(const std::vector<std::size_t>& widths) {
  if (widths.empty()) return 0;
  std::size_t sum = 0;
  for (auto width : widths) sum += width + 2;
  return sum + widths.size() - 1;
}

std::string render_table(const std::vector<std::string>& headers,
                         const std::vector<std::vector<std::string>>& rows) {
  if (headers.empty()) return {};
  const auto widths = table_widths(headers, rows);
  std::string out = table_border(widths, '+', '+', '-') + "\n";
  out += table_row_line(widths, headers) + "\n";
  out += "+" + std::string(table_inner_width(widths), '=') + "+\n";
  for (std::size_t r = 0; r < rows.size(); ++r) {
    out += table_row_line(widths, rows[r]);
    out.push_back('\n');
    if (r + 1 < rows.size()) out += table_border(widths, '|', '+', '-') + "\n";
  }
  out += table_border(widths, '+', '+', '-');
  return out;
}

}  // namespace

std::string format_change(const DiffEntry& entry, bool use_unicode) {
  return format_change_with_arrow(entry, report::diff_arrow(use_unicode));
}

std::string rule_line(const std::string& title, bool use_unicode) {
  return rule_line_impl(title, use_unicode);
}

namespace {

std::vector<std::size_t> changed_entry_indices(
  const std::vector<DiffEntry>& entries) {
  std::vector<std::size_t> changed;
  for (std::size_t i = 0; i < entries.size(); ++i)
    if (entries[i].status() != DiffStatus::Unchanged) changed.push_back(i);
  return changed;
}

std::vector<std::string> build_verdict_notes(
  const DiffResult& result, const std::vector<DiffEntry>& entries) {
  std::vector<std::string> notes(entries.size());
  if (!result.has_verdicts || result.verdicts.size() != entries.size())
    return notes;
  for (std::size_t i = 0; i < result.verdicts.size(); ++i) {
    const auto& verdict = result.verdicts[i];
    if (verdict.kind == VerdictKind::Fails) {
      notes[i] = "FAILS";
    } else if (verdict.kind == VerdictKind::Replaces) {
      notes[i] = "replaces " + entry_location(entries[verdict.replaces_index]);
      notes[verdict.replaces_index] =
        "replaced by " + entry_location(entries[i]);
    }
  }
  return notes;
}

std::vector<std::vector<std::string>> build_diff_rows(
  const std::vector<DiffEntry>& entries,
  const std::vector<std::size_t>& changed,
  const std::vector<std::string>& notes, bool with_gate) {
  std::vector<std::vector<std::string>> rows;
  const bool use_unicode = report::console_uses_unicode();
  for (std::size_t index : changed) {
    const auto& entry = entries[index];
    std::vector<std::string> row = {std::string(status_text(entry.status())),
                                    entry_location(entry),
                                    format_change(entry, use_unicode)};
    if (with_gate) row.push_back(notes[index]);
    rows.push_back(std::move(row));
  }
  return rows;
}

std::size_t count_diff_status(const std::vector<DiffEntry>& entries,
                              const std::vector<std::size_t>& changed,
                              DiffStatus status) {
  return static_cast<std::size_t>(std::count_if(
    changed.begin(), changed.end(),
    [&](std::size_t index) { return entries[index].status() == status; }));
}

void append_net_summary(std::string& out, const std::vector<DiffEntry>& entries,
                        const std::vector<std::size_t>& changed) {
  const std::array<std::pair<DiffStatus, const char*>, 4> labels = {{
    {DiffStatus::Regressed, "regressed"},
    {DiffStatus::Improved, "improved"},
    {DiffStatus::New, "new"},
    {DiffStatus::Removed, "removed"},
  }};
  bool first = true;
  for (const auto& [status, label] : labels) {
    const auto count = count_diff_status(entries, changed, status);
    if (count == 0) continue;
    if (!first) out += ", ";
    first = false;
    out += std::to_string(count) + " " + label;
  }
  if (first) out += "no changes";
}

void append_gate_summary(std::string& out, const DiffResult& result) {
  if (!result.has_verdicts) return;
  const auto failures = static_cast<std::size_t>(std::count_if(
    result.verdicts.begin(), result.verdicts.end(),
    [](const Verdict& verdict) { return verdict.kind == VerdictKind::Fails; }));
  if (failures == 0) {
    out += "\nGate: no function fails the gate.";
  } else if (failures == 1) {
    out += "\nGate: 1 function fails: REGRESSED or NEW above the threshold.";
  } else {
    out += "\nGate: " + std::to_string(failures) +
           " functions fail: REGRESSED or NEW above the threshold.";
  }
}

std::string render_changed_diff(const DiffResult& result,
                                const std::vector<DiffEntry>& entries,
                                const std::vector<std::size_t>& changed) {
  const auto notes = build_verdict_notes(result, entries);
  const bool with_gate = std::ranges::any_of(
    changed, [&](std::size_t index) { return !notes[index].empty(); });
  std::vector<std::string> headers = {"Status", "Location", "Change"};
  if (with_gate) headers.emplace_back("Gate");
  const auto rows = build_diff_rows(entries, changed, notes, with_gate);
  const std::string title =
    "Complexity diff (vs " + report::escape_controls(result.label) + ")";
  std::string out = "\n" + rule_line(title, report::console_uses_unicode()) +
                    "\n" + render_table(headers, rows) + "\n\nNet: ";
  append_net_summary(out, entries, changed);
  append_gate_summary(out, result);
  return out;
}

void append_ignored_by_change(std::string& out, const DiffResult& result) {
  if (result.report.ignored_by_change.empty()) return;
  if (!out.empty()) out.push_back('\n');
  out += "Hidden by an ignore comment now and not at " +
         report::escape_controls(result.git_ref) +
         " (the gate does not count these):";
  for (const auto& function : result.report.ignored_by_change) {
    out += "\n  " + report::escape_controls(function.file_path) + ":" +
           std::to_string(function.line_start) + " " +
           report::escape_controls(function.func_name) + " " +
           std::to_string(function.complexity);
  }
}

}  // namespace

std::string render_diff(const DiffResult& result) {
  std::string out;
  const auto& entries = result.report.entries;
  const auto changed = changed_entry_indices(entries);
  if (changed.empty()) {
    out = "No functions changed relative to " +
          report::escape_controls(result.label) + ".";
  } else {
    out = render_changed_diff(result, entries, changed);
  }
  append_ignored_by_change(out, result);
  return out;
}
