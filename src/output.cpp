#include <cstdio>
#include <cstdlib>
#include <ostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#define ISATTY _isatty
#define FILENO _fileno
#else
#include <unistd.h>
#define ISATTY isatty
#define FILENO fileno
#endif

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <ranges>
#include <utility>

#include "../include/output.h"

namespace term {

static inline bool env_no_color() {
  const char* v = std::getenv("NO_COLOR");
  return v != nullptr;  // https://no-color.org/
}

static inline void enable_win_vt_if_possible(ColorConfig& cfg, bool for_stdout,
                                             bool for_stderr) {
#ifdef _WIN32
  auto try_enable = [](DWORD handle_id) -> bool {
    HANDLE h = GetStdHandle(handle_id);
    if (h == INVALID_HANDLE_VALUE || h == NULL) return false;
    DWORD mode = 0;
    if (!GetConsoleMode(h, &mode)) return false;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return true;
    DWORD new_mode = mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    return SetConsoleMode(h, new_mode) != 0;
  };
  if (for_stdout) cfg.ansi_enabled_stdout = try_enable(STD_OUTPUT_HANDLE);
  if (for_stderr) cfg.ansi_enabled_stderr = try_enable(STD_ERROR_HANDLE);
#else
  (void)cfg;
  (void)for_stdout;
  (void)for_stderr;
#endif
}

static inline bool stream_supports_color(std::ostream& os, bool is_stderr,
                                         const ColorConfig& cfg) {
  if (env_no_color()) return false;
  FILE* f = is_stderr ? stderr : stdout;
  if (!ISATTY(FILENO(f))) return false;
#ifdef _WIN32
  return is_stderr ? cfg.ansi_enabled_stderr : cfg.ansi_enabled_stdout;
#else
  (void)os;
  return true;
#endif
}

const char* code(Style s) {
  switch (s) {
    case Style::reset:
      return "\x1b[0m";
    case Style::bold:
      return "\x1b[1m";
    case Style::dim:
      return "\x1b[2m";
    case Style::red:
      return "\x1b[31m";
    case Style::green:
      return "\x1b[32m";
    case Style::yellow:
      return "\x1b[33m";
    case Style::blue:
      return "\x1b[34m";
    case Style::magenta:
      return "\x1b[35m";
    case Style::cyan:
      return "\x1b[36m";
  }
  return "";
}

void Painter::init(bool json_mode, bool csv_mode, ColorMode color, bool plain) {
  if (json_mode || csv_mode || plain || color == ColorMode::No) {
    out_enabled = false;
    err_enabled = false;
    return;
  }
  enable_win_vt_if_possible(cfg, true, true);
  if (color == ColorMode::Yes) {
    out_enabled = true;
    err_enabled = true;
    return;
  }
  out_enabled = stream_supports_color(std::cout, false, cfg);
  err_enabled = stream_supports_color(std::cerr, true, cfg);
}

}  // namespace term

namespace report {

bool any_exceeds(const std::vector<Row>& rows, int max_complexity_allowed,
                 bool ignore_complexity) {
  if (ignore_complexity) return false;
  for (const auto& r : rows) {
    if (r.fn.complexity > (unsigned)max_complexity_allowed) return true;
  }
  return false;
}

static std::string lower_ascii(std::string value) {
  for (char& c : value)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return value;
}

static inline void sort_rows(std::vector<Row>& rows, SortType sort) {
  auto rows_cmp_name = [](const Row& a, const Row& b) {
    if (a.file != b.file) return a.file < b.file;
    const std::string a_lower = lower_ascii(a.fn.name);
    const std::string b_lower = lower_ascii(b.fn.name);
    if (a_lower != b_lower) return a_lower < b_lower;
    if (a.fn.name != b.fn.name) return a.fn.name < b.fn.name;
    if (a.fn.row != b.fn.row) return a.fn.row < b.fn.row;
    return a.fn.complexity < b.fn.complexity;
  };
  auto rows_cmp_asc = [](const Row& a, const Row& b) {
    if (a.fn.complexity != b.fn.complexity)
      return a.fn.complexity < b.fn.complexity;
    if (a.file != b.file) return a.file < b.file;
    if (a.fn.name != b.fn.name) return a.fn.name < b.fn.name;
    return a.fn.row < b.fn.row;
  };
  auto rows_cmp_desc = [](const Row& a, const Row& b) {
    if (a.fn.complexity != b.fn.complexity)
      return a.fn.complexity > b.fn.complexity;
    if (a.file != b.file) return a.file < b.file;
    if (a.fn.name != b.fn.name) return a.fn.name < b.fn.name;
    return a.fn.row < b.fn.row;
  };

  switch (sort) {
    case NAME:
      std::sort(rows.begin(), rows.end(), rows_cmp_name);
      break;
    case ASC:
      std::sort(rows.begin(), rows.end(), rows_cmp_asc);
      break;
    case DESC:
      std::sort(rows.begin(), rows.end(), rows_cmp_desc);
      break;
  }
}

void sort_functions(std::vector<FunctionComplexity>& functions, SortType sort) {
  auto cmp_name = [](const FunctionComplexity& a, const FunctionComplexity& b) {
    const std::string a_lower = lower_ascii(a.name);
    const std::string b_lower = lower_ascii(b.name);
    if (a_lower != b_lower) return a_lower < b_lower;
    if (a.name != b.name) return a.name < b.name;
    if (a.row != b.row) return a.row < b.row;
    return a.complexity < b.complexity;
  };
  auto cmp_asc = [](const FunctionComplexity& a, const FunctionComplexity& b) {
    if (a.complexity != b.complexity) return a.complexity < b.complexity;
    if (a.name != b.name) return a.name < b.name;
    return a.row < b.row;
  };
  auto cmp_desc = [](const FunctionComplexity& a, const FunctionComplexity& b) {
    if (a.complexity != b.complexity) return a.complexity > b.complexity;
    if (a.name != b.name) return a.name < b.name;
    return a.row < b.row;
  };
  switch (sort) {
    case NAME:
      std::sort(functions.begin(), functions.end(), cmp_name);
      break;
    case ASC:
      std::sort(functions.begin(), functions.end(), cmp_asc);
      break;
    case DESC:
      std::sort(functions.begin(), functions.end(), cmp_desc);
      break;
  }
}

static void filter_rows(std::vector<Row>& rows, int max_complexity_allowed,
                        bool ignore_complexity, DetailType detail,
                        bool failed) {
  const auto exceeds = [&](const Row& r) {
    return std::cmp_less_equal(r.fn.complexity, max_complexity_allowed);
  };
  if (failed) {
    auto tail = std::ranges::remove_if(rows, exceeds);
    rows.erase(tail.begin(), rows.end());
    return;
  }
  if (detail == LOW && !ignore_complexity) {
    auto tail = std::ranges::remove_if(rows, exceeds);
    rows.erase(tail.begin(), rows.end());
  }
}

std::string render_json(std::vector<Row> rows, SortType sort,
                        int max_complexity_allowed, bool ignore_complexity,
                        DetailType detail, bool failed) {
  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed);
  sort_rows(rows, sort);
  return serialize_json(rows);
}

std::string render_csv(std::vector<Row> rows, SortType sort,
                       int max_complexity_allowed, bool ignore_complexity,
                       DetailType detail, bool failed) {
  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed);
  sort_rows(rows, sort);
  return serialize_csv(rows);
}

void print_json(std::vector<Row> rows, SortType sort,
                int max_complexity_allowed, bool ignore_complexity,
                DetailType detail) {
  std::cout << render_json(std::move(rows), sort, max_complexity_allowed,
                           ignore_complexity, detail, false);
}

void print_csv(std::vector<Row> rows, SortType sort, int max_complexity_allowed,
               bool ignore_complexity, DetailType detail) {
  std::cout << render_csv(std::move(rows), sort, max_complexity_allowed,
                          ignore_complexity, detail, false);
}

void print_table(std::vector<Row> rows, SortType sort, int max_fn_width,
                 int max_complexity_allowed, bool ignore_complexity, bool quiet,
                 DetailType detail, bool failed, bool plain, int top,
                 ColorMode color) {
  // Quiet mode: suppress all output entirely
  if (quiet) return;

  filter_rows(rows, max_complexity_allowed, ignore_complexity, detail, failed);
  if (top > 0) {
    sort = DESC;
  }
  sort_rows(rows, sort);
  if (top > 0 && static_cast<size_t>(top) < rows.size())
    rows.resize(static_cast<size_t>(top));

  if (plain) {
    for (const auto& r : rows)
      std::cout << r.file << ':' << row_line_start(r) << ' ' << r.fn.name << ' '
                << r.fn.complexity << '\n';
    return;
  }

  term::Painter painter;
  painter.init(false, false, color, plain);

  const std::string file_header = "File";
  const std::string func_header = "Function";
  const std::string cc_header = "cognitive complexity";

  auto digits = [](unsigned int v) -> int {
    int d = 1;
    while (v >= 10) {
      v /= 10;
      ++d;
    }
    return d;
  };

  int file_w = static_cast<int>(file_header.size());
  int fn_w = static_cast<int>(func_header.size());
  int cc_w = static_cast<int>(cc_header.size());
  for (const auto& r : rows) {
    file_w = std::max(file_w, static_cast<int>(r.file.size()));
    std::string suffix = "@" + std::to_string(r.fn.row + 1);
    fn_w = std::max(fn_w, static_cast<int>(r.fn.name.size() + suffix.size()));
    cc_w = std::max(cc_w, digits(r.fn.complexity));
  }
  if (max_fn_width > 0) fn_w = std::max(8, std::min(fn_w, max_fn_width));

  if (painter.out_enabled) std::cout << term::code(term::Style::bold);
  std::cout << std::left << std::setw(file_w) << file_header << "  "
            << std::left << std::setw(fn_w) << func_header << "  " << std::left
            << std::setw(cc_w) << cc_header;
  if (painter.out_enabled) std::cout << term::code(term::Style::reset);
  std::cout << '\n';

  for (const auto& r : rows) {
    std::string suffix = " @ " + std::to_string(r.fn.row + 1);
    std::string base = r.fn.name;
    std::string fn_name = base + suffix;
    if (static_cast<int>(fn_name.size()) > fn_w) {
      int avail = fn_w - static_cast<int>(suffix.size());
      if (avail > 3) {
        fn_name =
          base.substr(0, static_cast<size_t>(avail - 3)) + "..." + suffix;
      } else if (avail > 0) {
        fn_name = base.substr(0, static_cast<size_t>(avail)) + suffix;
      } else {
        fn_name = suffix.size() > static_cast<size_t>(fn_w)
                    ? suffix.substr(0, static_cast<size_t>(fn_w))
                    : suffix;
      }
    }

    std::cout << std::left << std::setw(file_w) << r.file << "  " << std::left
              << std::setw(fn_w) << fn_name << "  ";
    bool exceeds = r.fn.complexity > (unsigned)max_complexity_allowed;
    if (painter.out_enabled) {
      std::cout << term::code(exceeds ? term::Style::red : term::Style::green)
                << std::setw(cc_w) << r.fn.complexity
                << term::code(term::Style::reset);
    } else {
      std::cout << std::setw(cc_w) << r.fn.complexity;
    }
    if ((!ignore_complexity) && exceeds) {
      std::string note =
        "  (exceeds " + std::to_string(max_complexity_allowed) + ")";
      if (painter.out_enabled) {
        std::cout << term::code(term::Style::red) << note
                  << term::code(term::Style::reset);
      } else {
        std::cout << note;
      }
    }
    std::cout << '\n';
  }
}

}  // namespace report
