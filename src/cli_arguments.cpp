#include <algorithm>
#include <cctype>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "../include/cli_arguments.h"
#include "../include/gsg.h"
#include "../include/languages.h"

std::vector<std::string> args_to_string(char** args, int total) {
  std::vector<std::string> strings;

  for (int i = 1; i < total; i++) {
    std::string s(args[i]);
    strings.push_back(s);
  }

  return strings;
}

namespace {

std::string trim_copy(const std::string& value) {
  size_t begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  size_t end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

std::vector<std::string> split_csv(const std::string& value) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= value.size()) {
    size_t comma = value.find(',', start);
    std::string tok = value.substr(
      start, comma == std::string::npos ? std::string::npos : (comma - start));
    tok = trim_copy(tok);
    if (!tok.empty()) out.push_back(std::move(tok));
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return out;
}

void parse_languages_list(const std::string& value,
                          std::vector<Language>& out) {
  for (const auto& tok : split_csv(value)) {
    Language lang = language_from_token(tok);
    if (lang == Language::Unknown)
      throw std::invalid_argument("Unknown language in --lang: '" + tok + "'");
    if (std::ranges::find(out, lang) == out.end()) out.push_back(lang);
  }
}

int parse_nonnegative_int(const std::string& value, const std::string& option) {
  if (value.empty())
    throw std::invalid_argument("Expected a number for " + option);
  try {
    size_t used = 0;
    long long parsed = std::stoll(value, &used);
    if (used != value.size() || parsed < 0 ||
        parsed > std::numeric_limits<int>::max())
      throw std::invalid_argument("Expected a number for " + option);
    return static_cast<int>(parsed);
  } catch (const std::invalid_argument&) {
    throw std::invalid_argument("Expected a number for " + option);
  } catch (const std::out_of_range&) {
    throw std::invalid_argument("Expected a number for " + option);
  }
}

bool parse_bool_attached(const std::optional<std::string>& attached,
                         const std::string& option) {
  if (!attached.has_value()) return true;
  if (*attached == "true") return true;
  if (*attached == "false") return false;
  throw std::invalid_argument("Invalid value '" + *attached + "' for " +
                              option + "; expected true or false");
}

struct SplitOption {
  std::string name;
  std::optional<std::string> attached;
};

SplitOption split_option(const std::string& token) {
  size_t eq = token.find('=');
  if (eq != std::string::npos) {
    return SplitOption{.name = token.substr(0, eq),
                       .attached = token.substr(eq + 1)};
  }
  return SplitOption{.name = token, .attached = std::nullopt};
}

std::string take_value(const SplitOption& option, size_t& index,
                       const std::vector<std::string>& arguments,
                       const std::string& display) {
  if (option.attached.has_value()) return *option.attached;
  if (index + 1 >= arguments.size())
    throw std::invalid_argument("Expected a value after " + display);
  ++index;
  return arguments[index];
}

bool is_bool_flag_name(const std::string& name) {
  return name == "--quiet" || name == "-q" || name == "--ignore-complexity" ||
         name == "-i" || name == "--failed" || name == "-f" ||
         name == "--staged" || name == "--plain" ||
         name == "--suggest-refactors" || name == "--fix" ||
         name == "--dry-run" || name == "--check-script" ||
         name == "--no-ignore" || name == "--report-ignored" ||
         name == "--force-exclude" || name == "--isolated" ||
         name == "--snapshot-create" || name == "--snapshot-ignore";
}

void apply_bool_flag(const std::string& name, bool value,
                     CLI_PARSE_RESULT& res) {
  CLI_ARGUMENTS& args = res.args;
  if (name == "--quiet" || name == "-q") {
    args.quiet = value;
    res.has_quiet = true;
  } else if (name == "--ignore-complexity" || name == "-i") {
    args.ignore_complexity = value;
    res.has_ignore_complexity = true;
  } else if (name == "--failed" || name == "-f") {
    args.failed = value;
    res.has_failed = true;
  } else if (name == "--staged") {
    args.staged = value;
    res.has_staged = true;
  } else if (name == "--plain") {
    args.plain = value;
    res.has_plain = true;
  } else if (name == "--suggest-refactors") {
    args.suggest_refactors = value;
    res.has_suggest_refactors = true;
  } else if (name == "--fix") {
    args.fix = value;
    res.has_fix = true;
  } else if (name == "--dry-run") {
    args.dry_run = value;
    res.has_dry_run = true;
  } else if (name == "--check-script") {
    args.check_script = value;
    res.has_check_script = true;
  } else if (name == "--no-ignore") {
    args.no_ignore = value;
    res.has_no_ignore = true;
  } else if (name == "--report-ignored") {
    args.report_ignored = value;
    res.has_report_ignored = true;
  } else if (name == "--force-exclude") {
    args.force_exclude = value;
    res.has_force_exclude = true;
  } else if (name == "--isolated") {
    args.isolated = value;
    res.has_isolated = true;
  } else if (name == "--snapshot-create") {
    args.snapshot_create = value;
    res.has_snapshot_create = true;
  } else if (name == "--snapshot-ignore") {
    args.snapshot_ignore = value;
    res.has_snapshot_ignore = true;
  }
}

bool is_old_multichar_short(const std::string& name) {
  return name == "-mx" || name == "-fw" || name == "-csv" || name == "-json";
}

bool parse_bool_override(const std::string& value, bool& out) {
  if (value == "true") {
    out = true;
    return true;
  }
  if (value == "false") {
    out = false;
    return true;
  }
  return false;
}

}  // namespace

CLI_ARGUMENTS load_from_vs_arguments(std::vector<std::string>& arguments) {
  CLI_PARSE_RESULT parsed = parse_arguments_relaxed(arguments);
  if (parsed.args.paths.empty() && !parsed.args.show_help)
    throw std::invalid_argument("Expected at least one path");
  return parsed.args;
}

CLI_PARSE_RESULT parse_arguments_relaxed(std::vector<std::string>& arguments) {
  CLI_PARSE_RESULT res;
  bool end_of_options = false;

  for (size_t i = 0; i < arguments.size(); ++i) {
    const std::string& token = arguments[i];
    if (end_of_options || token.empty() || token == "-" ||
        token.front() != '-' || token == "--") {
      if (token == "--" && !end_of_options) {
        end_of_options = true;
        continue;
      }
      res.args.paths.push_back(token);
      continue;
    }

    SplitOption option = split_option(token);
    if (token.size() >= 2 && token[0] == '-' && token[1] != '-') {
      if (is_old_multichar_short(option.name)) {
        // Legacy multi-character aliases take precedence over short clusters.
      } else if (!option.attached.has_value() && token.size() > 3 &&
                 (token.starts_with("-mx") || token.starts_with("-fw"))) {
        option.name = token.substr(0, 3);
        option.attached = token.substr(3);
      } else if (option.name.size() > 2) {
        bool value_option = false;
        for (size_t k = 1; k < option.name.size(); ++k) {
          const char c = option.name[k];
          if (c == 'q') {
            apply_bool_flag("-q", true, res);
            continue;
          }
          if (c == 'i') {
            apply_bool_flag("-i", true, res);
            continue;
          }
          if (c == 'f') {
            apply_bool_flag("-f", true, res);
            continue;
          }
          if (c == 'h') {
            res.args.show_help = true;
            res.has_help = true;
            continue;
          }
          if (c == 'V') {
            res.args.show_version = true;
            res.has_version = true;
            continue;
          }
          if (c == 'e' || c == 'x' || c == 'l' || c == 'C' || c == 's' ||
              c == 't' || c == 'd') {
            std::optional<std::string> value;
            if (k + 1 < option.name.size())
              value = option.name.substr(k + 1);
            else if (option.attached.has_value())
              value = option.attached;
            option.name = std::string("-") + c;
            option.attached = std::move(value);
            value_option = true;
            break;
          }
          throw std::invalid_argument("Invalid argument: '" + token +
                                      "' on call, use the valid arguments");
        }
        if (!value_option) {
          if (option.attached.has_value())
            throw std::invalid_argument("Invalid argument: '" + token +
                                        "' on call, use the valid arguments");
          continue;
        }
      }
    }
    const std::string& name = option.name;

    if (is_bool_flag_name(name)) {
      bool value = true;
      if (option.attached.has_value()) {
        if (!parse_bool_override(*option.attached, value))
          throw std::invalid_argument("Invalid value '" + *option.attached +
                                      "' for " + name +
                                      "; expected true or false");
      }
      apply_bool_flag(name, value, res);
      continue;
    }

    if (name == "--help" || name == "-h") {
      res.args.show_help = true;
      res.has_help = true;
      continue;
    }
    if (name == "--version" || name == "-V") {
      res.args.show_version = true;
      res.has_version = true;
      continue;
    }
    if (name == "--max-complexity-allowed" || name == "--max-complexity" ||
        name == "-mx") {
      std::string value = take_value(option, i, arguments, name);
      res.args.max_complexity_allowed =
        parse_nonnegative_int(value, "max complexity allowed");
      res.has_max_complexity = true;
      continue;
    }
    if (name == "--lang" || name == "-l") {
      std::string value = take_value(option, i, arguments, name);
      parse_languages_list(value, res.args.languages);
      res.has_lang = true;
      continue;
    }
    if (name == "--exclude" || name == "-x" || name == "-e") {
      std::string value = take_value(option, i, arguments, name);
      for (auto& item : split_csv(value))
        res.args.excludes.push_back(std::move(item));
      res.has_excludes = true;
      continue;
    }
    if (name == "--select") {
      std::string value = take_value(option, i, arguments, name);
      for (auto& item : split_csv(value))
        res.args.select.push_back(std::move(item));
      res.has_select = true;
      continue;
    }
    if (name == "--ignore") {
      std::string value = take_value(option, i, arguments, name);
      for (auto& item : split_csv(value))
        res.args.ignore.push_back(std::move(item));
      res.has_ignore = true;
      continue;
    }
    if (name == "--max-fn-width" || name == "-fw") {
      std::string value = take_value(option, i, arguments, name);
      res.args.max_function_width =
        parse_nonnegative_int(value, "max function width");
      res.has_max_fn_width = true;
      continue;
    }
    if (name == "--detail") {
      std::string value = take_value(option, i, arguments, name);
      if (value == "low")
        res.args.detail = LOW;
      else if (value == "normal")
        res.args.detail = NORMAL;
      else
        throw std::invalid_argument(
          "Invalid detail level, use 'low' or 'normal'");
      res.has_detail = true;
      continue;
    }
    if (name == "--sort" || name == "-s") {
      std::string value = take_value(option, i, arguments, name);
      if (value == "asc")
        res.args.sort = ASC;
      else if (value == "desc")
        res.args.sort = DESC;
      else if (value == "file_name" || value == "name")
        res.args.sort = NAME;
      else
        throw std::invalid_argument(
          "Invalid sort order, use 'asc', 'desc', or 'file_name'");
      res.has_sort = true;
      continue;
    }
    if (name == "--output-csv" || name == "-csv") {
      if (option.attached.has_value())
        res.args.output_csv = parse_bool_attached(option.attached, name);
      else
        res.args.output_csv = true;
      res.has_output_csv = true;
      continue;
    }
    if (name == "--output-json" || name == "-json") {
      if (option.attached.has_value())
        res.args.output_json = parse_bool_attached(option.attached, name);
      else
        res.args.output_json = true;
      res.has_output_json = true;
      continue;
    }
    if (name == "--output-format") {
      std::string value = take_value(option, i, arguments, name);
      for (const auto& raw : split_csv(value)) {
        if (raw == "csv")
          res.args.output_formats.push_back(OutputFormat::Csv);
        else if (raw == "json")
          res.args.output_formats.push_back(OutputFormat::Json);
        else if (raw == "gitlab")
          res.args.output_formats.push_back(OutputFormat::Gitlab);
        else if (raw == "sarif")
          res.args.output_formats.push_back(OutputFormat::Sarif);
        else
          throw std::invalid_argument("Invalid output format '" + raw +
                                      "', use csv, json, gitlab, or sarif");
      }
      res.has_output_formats = true;
      continue;
    }
    if (name == "--output") {
      res.args.output = take_value(option, i, arguments, name);
      res.has_output = true;
      continue;
    }
    if (name == "--color" || name == "-C") {
      std::string value = take_value(option, i, arguments, name);
      if (value == "auto")
        res.args.color = ColorMode::Auto;
      else if (value == "yes")
        res.args.color = ColorMode::Yes;
      else if (value == "no")
        res.args.color = ColorMode::No;
      else
        throw std::invalid_argument(
          "Invalid color mode, use 'auto', 'yes', or 'no'");
      res.has_color = true;
      continue;
    }
    if (name == "--top" || name == "-t") {
      std::string value = take_value(option, i, arguments, name);
      int parsed = parse_nonnegative_int(value, "top");
      if (parsed <= 0)
        throw std::invalid_argument("Invalid value '" + value +
                                    "' for --top; expected a positive integer");
      res.args.top = parsed;
      res.has_top = true;
      continue;
    }
    if (name == "--config") {
      res.args.config_path = take_value(option, i, arguments, name);
      res.has_config = true;
      continue;
    }
    if (name == "--cache-dir") {
      res.args.cache_dir = take_value(option, i, arguments, name);
      res.has_cache_dir = true;
      continue;
    }
    if (name == "--diff" || name == "-d") {
      res.args.diff = take_value(option, i, arguments, name);
      res.has_diff = true;
      continue;
    }
    if (name == "--diff-only") {
      res.args.diff_only = take_value(option, i, arguments, name);
      res.has_diff_only = true;
      continue;
    }
    if (name == "--explain") {
      res.args.explain = take_value(option, i, arguments, name);
      res.has_explain = true;
      continue;
    }
    throw std::invalid_argument("Invalid argument: '" + token +
                                "' on call, use the valid arguments");
  }

  if (res.has_config && res.has_isolated)
    throw std::invalid_argument(
      "The argument '--isolated' cannot be used with '--config'");
  if (res.has_plain && res.has_quiet)
    throw std::invalid_argument(
      "The argument '--plain' cannot be used with '--quiet'");

  res.has_paths = !res.args.paths.empty();
  return res;
}
