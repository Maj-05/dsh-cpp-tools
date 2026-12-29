// Pocket Convert —— 纯文本转换 MCP 服务（C++20，零第三方依赖）。
// 通过 stdio 上的 MCP（JSON-RPC 2.0）协议提供四个文本处理工具：
//   convert_case  : 大小写 / 命名风格转换（upper/lower/title/snake/kebab/camel/pascal）
//   extract_lines : 按简单子串或正则表达式过滤文本行
//   word_count    : 统计行数、词数、字符数与最长行长度
//   format_table  : 将 JSON 对象数组渲染为 Markdown 表格
#include "cpptools.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace cpptools;

namespace {

/* ---------------- 通用辅助 ---------------- */

bool is_word_char(unsigned char c) {
  // 非 ASCII 字节按“词内字符”处理，避免拆坏 UTF-8 序列。
  return std::isalnum(c) != 0 || c >= 0x80;
}

// 把混合风格文本切成单词：非字母数字作分隔符，同时识别 camelCase / HTTPServer 边界。
std::vector<std::string> split_words(std::string_view text) {
  std::vector<std::string> words;
  std::string cur;
  auto flush = [&]() {
    if (!cur.empty()) { words.push_back(cur); cur.clear(); }
  };
  for (size_t i = 0; i < text.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    if (!is_word_char(c)) { flush(); continue; }
    bool boundary = false;
    if (std::isupper(c) && !cur.empty()) {
      unsigned char prev = static_cast<unsigned char>(cur.back());
      if (std::islower(prev) || std::isdigit(prev)) {
        boundary = true; // helloWorld -> hello | World
      } else if (std::isupper(prev) && i + 1 < text.size() &&
                 std::islower(static_cast<unsigned char>(text[i + 1]))) {
        boundary = true; // HTTPServer -> HTTP | Server
      }
    }
    if (boundary) flush();
    cur.push_back(static_cast<char>(c));
  }
  flush();
  return words;
}

std::string upper_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string capitalize(std::string w) {
  if (w.empty()) return w;
  w[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
  for (size_t i = 1; i < w.size(); ++i)
    w[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(w[i])));
  return w;
}

std::string join(const std::vector<std::string>& parts, std::string_view sep) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) out += sep;
    out += parts[i];
  }
  return out;
}

// UTF-8 码点数量；非法/孤立字节按单字符计。
size_t utf8_length(std::string_view s) {
  size_t n = 0;
  for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
  return n;
}

std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> lines;
  std::istringstream in{std::string(text)};
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(line);
  }
  return lines;
}

/* ---------------- 工具 1：convert_case ---------------- */

Json tool_convert_case(const Json& args) {
  try {
    if (!args.has("text")) throw std::runtime_error("missing required parameter 'text'");
    std::string text = args.at("text").as_string();
    std::string mode = to_lower(trim(args.at("mode").as_string("lower")));
    if (mode.empty()) mode = "lower";

    // upper/lower 保留原有分隔符，仅转换字母大小写。
    if (mode == "upper") return tool_result_text(upper_ascii(text));
    if (mode == "lower") return tool_result_text(lower_ascii(text));

    auto words = split_words(text);
    if (mode == "snake") {
      for (auto& w : words) w = lower_ascii(w);
      return tool_result_text(join(words, "_"));
    }
    if (mode == "kebab") {
      for (auto& w : words) w = lower_ascii(w);
      return tool_result_text(join(words, "-"));
    }
    if (mode == "title") {
      for (auto& w : words) w = capitalize(w);
      return tool_result_text(join(words, " "));
    }
    if (mode == "camel") {
      std::vector<std::string> out;
      out.reserve(words.size());
      for (size_t i = 0; i < words.size(); ++i)
        out.push_back(i == 0 ? lower_ascii(words[i]) : capitalize(words[i]));
      return tool_result_text(join(out, ""));
    }
    if (mode == "pascal") {
      for (auto& w : words) w = capitalize(w);
      return tool_result_text(join(words, ""));
    }
    return tool_result_text("Error: unknown mode '" + mode +
        "' (expected upper/lower/title/snake/kebab/camel/pascal)", true);
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception in convert_case", true);
  }
}

/* ---------------- 工具 2：extract_lines ---------------- */

Json tool_extract_lines(const Json& args) {
  try {
    if (!args.has("text")) throw std::runtime_error("missing required parameter 'text'");
    std::string text = args.at("text").as_string();
    std::string pattern = args.at("pattern").as_string();
    std::string mode = to_lower(trim(args.at("mode").as_string("contains")));
    if (mode.empty()) mode = "contains";
    int maxResults = static_cast<int>(args.at("maxResults").as_number(100));

    std::regex re;
    if (mode == "regex") {
      try {
        re = std::regex(pattern);
      } catch (const std::regex_error& e) {
        return tool_result_text(std::string("Error: invalid regex: ") + e.what(), true);
      }
    } else if (mode != "contains" && mode != "not_contains") {
      return tool_result_text("Error: unknown mode '" + mode +
          "' (expected contains/regex/not_contains)", true);
    }

    std::string out;
    int count = 0;
    for (const std::string& line : lines_of(text)) {
      bool hit = false;
      if (mode == "contains") {
        hit = line.find(pattern) != std::string::npos;
      } else if (mode == "not_contains") {
        hit = line.find(pattern) == std::string::npos;
      } else {
        try {
          hit = std::regex_search(line, re);
        } catch (const std::regex_error& e) {
          return tool_result_text(std::string("Error: regex match failed: ") + e.what(), true);
        }
      }
      if (!hit) continue;
      if (maxResults > 0 && count >= maxResults) break;
      if (count > 0) out += '\n';
      out += line;
      ++count;
    }
    return tool_result_text(out);
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception in extract_lines", true);
  }
}

/* ---------------- 工具 3：word_count ---------------- */

Json tool_word_count(const Json& args) {
  try {
    if (!args.has("text")) throw std::runtime_error("missing required parameter 'text'");
    std::string text = args.at("text").as_string();

    auto lines = lines_of(text);
    size_t words = 0;
    std::istringstream in(text);
    std::string token;
    while (in >> token) ++words;

    size_t longest = 0;
    for (const std::string& line : lines) longest = std::max(longest, utf8_length(line));

    Json out = Json::object();
    out.set("lines", Json::number(static_cast<double>(lines.size())));
    out.set("words", Json::number(static_cast<double>(words)));
    out.set("characters", Json::number(static_cast<double>(utf8_length(text))));
    out.set("longestLine", Json::number(static_cast<double>(longest)));
    return tool_result_text(out.dump());
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception in word_count", true);
  }
}

/* ---------------- 工具 4：format_table ---------------- */

std::string cell_text(const Json& v) {
  if (v.is_null()) return "";
  if (v.type == Json::Type::String) return v.str;
  return v.dump();
}

std::string escape_cell(std::string s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '\\' || c == '|') {
      out += '\\';
      out += c;
    } else if (c == '\r' || c == '\n') {
      if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
      out += "<br>";
    } else if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else out += c;
  }
  return out;
}

Json tool_format_table(const Json& args) {
  try {
    if (!args.has("json")) throw std::runtime_error("missing required parameter 'json'");
    std::string raw = args.at("json").as_string();
    int rows = static_cast<int>(args.at("rows").as_number(50));
    if (rows < 0) rows = 0;

    Json data = json_parse(raw);
    if (data.type != Json::Type::Array)
      return tool_result_text("Error: 'json' must be a JSON array of objects", true);

    std::vector<const Json*> objs;
    for (const Json& item : data.arr)
      if (item.type == Json::Type::Object) objs.push_back(&item);
    if (objs.empty()) return tool_result_text("No objects to display");

    // 取所有对象键的并集作为表头，按首次出现顺序排列。
    std::vector<std::string> headers;
    std::set<std::string> seen;
    for (const Json* o : objs) {
      for (const auto& kv : o->obj) {
        if (seen.insert(kv.first).second) headers.push_back(kv.first);
      }
    }

    if (headers.empty()) return tool_result_text("No columns to display");

    std::string md = "| ";
    for (size_t i = 0; i < headers.size(); ++i) {
      if (i) md += " | ";
      md += escape_cell(headers[i]);
    }
    md += " |\n| ";
    for (size_t i = 0; i < headers.size(); ++i) {
      if (i) md += " | ";
      md += "---";
    }
    md += " |";

    size_t n = std::min<size_t>(objs.size(), static_cast<size_t>(rows));
    for (size_t r = 0; r < n; ++r) {
      md += "\n| ";
      for (size_t i = 0; i < headers.size(); ++i) {
        if (i) md += " | ";
        auto it = objs[r]->obj.find(headers[i]);
        std::string cell = (it == objs[r]->obj.end()) ? "" : cell_text(it->second);
        md += escape_cell(cell);
      }
      md += " |";
    }
    return tool_result_text(md);
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception in format_table", true);
  }
}

/* ---------------- JSON Schema 构造 ---------------- */

Json str_prop(std::string description) {
  Json s = Json::object();
  s.set("type", Json::string("string"));
  s.set("description", Json::string(std::move(description)));
  return s;
}

Json int_prop(std::string description) {
  Json s = Json::object();
  s.set("type", Json::string("integer"));
  s.set("description", Json::string(std::move(description)));
  return s;
}

Json enum_prop(std::vector<std::string> values, std::string description) {
  Json s = str_prop(std::move(description));
  Json vals = Json::array();
  for (std::string& v : values) vals.arr.push_back(Json::string(std::move(v)));
  s.set("enum", std::move(vals));
  return s;
}

Json object_schema(std::vector<std::pair<std::string, Json>> props,
                   std::vector<std::string> required) {
  Json s = Json::object();
  s.set("type", Json::string("object"));
  Json p = Json::object();
  for (auto& kv : props) p.set(kv.first, std::move(kv.second));
  s.set("properties", std::move(p));
  Json req = Json::array();
  for (std::string& r : required) req.arr.push_back(Json::string(std::move(r)));
  s.set("required", std::move(req));
  s.set("additionalProperties", Json::boolean(false));
  return s;
}

} // namespace

int main() {
  std::vector<ToolDef> tools = {
    {"convert_case",
     "Convert text to upper/lower/title/snake/kebab/camel/pascal case.",
     object_schema(
       {{"text", str_prop("Input text to convert.")},
        {"mode", enum_prop({"upper", "lower", "title", "snake", "kebab", "camel", "pascal"},
                           "Target case style.")}},
       {"text", "mode"})},
    {"extract_lines",
     "Filter lines of text by substring, regex, or inverse substring match. Returns matched lines joined by newline.",
     object_schema(
       {{"text", str_prop("Input text, one record per line.")},
        {"pattern", str_prop("Substring or regular expression to match.")},
        {"mode", enum_prop({"contains", "regex", "not_contains"},
                           "Matching mode. Default: contains.")},
        {"maxResults", int_prop("Maximum number of returned lines; default 100, <=0 means no limit.")}},
       {"text", "pattern"})},
    {"word_count",
     "Count lines, whitespace-separated words, characters (UTF-8 code points) and longest line length.",
     object_schema(
       {{"text", str_prop("Input text to analyze.")}},
       {"text"})},
    {"format_table",
     "Render a JSON array of objects as a Markdown table; headers are the union of all object keys.",
     object_schema(
       {{"json", str_prop("JSON array string, e.g. [{\"a\":1},{\"a\":2,\"b\":\"x\"}].")},
        {"rows", int_prop("Maximum number of data rows. Default: 50.")}},
       {"json"})}
  };

  std::map<std::string, ToolHandler> handlers = {
    {"convert_case", tool_convert_case},
    {"extract_lines", tool_extract_lines},
    {"word_count", tool_word_count},
    {"format_table", tool_format_table}
  };
  return mcp_serve("pocket-convert", "1.0", tools, handlers);
}
