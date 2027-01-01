#include "test_harness.h"

std::string read_file(const std::filesystem::path& p) {
  std::ifstream ifs(p, std::ios::binary);
  if (!ifs) return {};
  std::string data((std::istreambuf_iterator<char>(ifs)),
                   std::istreambuf_iterator<char>());
  return data;
}

FileAnalysis analyze_source_full(const std::string& src, Language lang,
                                 std::string_view path, bool check_script) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return {};
  TsParser parser(ts_parser_new());
  ts_parser_set_language(parser.get(), info->grammar(path));
  return analyze_file_complexity(src, parser.get(), lang, check_script);
}

std::vector<FunctionComplexity> analyze_source(const std::string& src,
                                               Language lang,
                                               std::string_view path) {
  return analyze_source_full(src, lang, path).functions;
}

std::filesystem::path project_root() {
  static const std::filesystem::path root =
    std::filesystem::path(__FILE__).parent_path().parent_path();
  return root;
}

std::vector<FunctionComplexity> analyze_file(const std::filesystem::path& rel,
                                             Language lang) {
  return analyze_source(read_file(project_root() / rel), lang, rel.string());
}

FileAnalysis analyze_file_full(const std::filesystem::path& rel, Language lang,
                               bool check_script) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return {};
  TsParser parser(ts_parser_new());
  ts_parser_set_language(parser.get(), info->grammar(rel.string()));
  return analyze_file_complexity(read_file(project_root() / rel), parser.get(),
                                 lang, check_script);
}

unsigned int total(const std::vector<FunctionComplexity>& fns) {
  unsigned int sum = 0;
  for (const auto& fn : fns) sum += fn.complexity;
  return sum;
}

unsigned int compute_file_complexity_lang(const std::filesystem::path& rel,
                                          Language lang) {
  return analyze_file_full(rel, lang).complexity;
}

std::filesystem::path make_temp_dir(const std::string& name) {
  auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  auto dir = std::filesystem::temp_directory_path() /
             ("cognity_" + name + "_" + std::to_string(stamp));
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

void write_temp_file(const std::filesystem::path& path,
                     const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out << content;
}

std::vector<std::string> sorted_paths(const std::vector<std::string>& paths) {
  std::vector<std::string> sorted = paths;
  std::ranges::sort(sorted);
  return sorted;
}

FileAnalyzeResult throw_worker_error(const std::string&, const std::string&,
                                     TSParser*, const CLI_ARGUMENTS&, bool,
                                     bool, const RuleSet&, unsigned int) {
  throw std::runtime_error("worker boom");
}

FileAnalyzeResult throw_worker_nonstd(const std::string&, const std::string&,
                                      TSParser*, const CLI_ARGUMENTS&, bool,
                                      bool, const RuleSet&, unsigned int) {
  std::rethrow_exception(std::make_exception_ptr(WorkerFailure{}));
}

std::string last_worker_error;

void capture_worker_error(const std::string& message) {
  last_worker_error = message;
}

unsigned int row_cost(const std::vector<FunctionComplexity>& fns,
                      unsigned int row) {
  unsigned int sum = 0;
  for (const auto& fn : fns)
    for (const auto& line : fn.lines)
      if (line.row == row) sum += line.complexity;
  return sum;
}

unsigned int module_row_cost(const std::vector<FunctionComplexity>& fns,
                             unsigned int row) {
  unsigned int sum = 0;
  for (const auto& fn : fns) {
    if (fn.name != "<module>") continue;
    for (const auto& line : fn.lines)
      if (line.row == row) sum += line.complexity;
  }
  return sum;
}

void write_config_file(const std::filesystem::path& path,
                       const std::string& text) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

void remove_config_file(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

bool text_has(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

std::string toml_basic_string(const std::string& value) {
  std::string out = "\"";
  for (char c : value) {
    if (c == '\\')
      out += "\\\\";
    else if (c == '"')
      out += "\\\"";
    else
      out += c;
  }
  out += '"';
  return out;
}

CLI_PARSE_RESULT cli_with_paths(std::vector<std::string> paths) {
  CLI_PARSE_RESULT parsed;
  parsed.args.paths = std::move(paths);
  parsed.has_paths = !parsed.args.paths.empty();
  return parsed;
}

const nlohmann::json* entries_of(const nlohmann::json& root) {
  const auto it = root.find("entries");
  if (it == root.end() || !it->is_object()) return nullptr;
  return &(*it);
}

CLI_PARSE_RESULT parse_test_args(std::vector<std::string> args) {
  return parse_arguments_relaxed(args);
}

nlohmann::json parse_json_checked(const std::string& text) {
  try {
    return nlohmann::json::parse(text);
  } catch (const nlohmann::json::exception&) {
    return {};
  }
}

bool expect_parse_throws(const std::vector<std::string>& args,
                         const char* label) {
  auto copy = args;
  try {
    (void)parse_arguments_relaxed(copy);
  } catch (const std::invalid_argument&) {
    return true;
  }
  std::cerr << "CLI parse should fail for " << label << "\n";
  return false;
}
