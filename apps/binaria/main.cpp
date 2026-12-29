// Pocket Binaria —— 二进制分析 MCP 服务（C++20，零第三方依赖）。
// 工具：
//   inspect_file  —— 读取文件，返回大小、前 16 字节 hex、魔数识别的文件类型与 ASCII 字符串抽样；
//   find_strings  —— 提取文件中的连续可打印 ASCII 字符串，按子串过滤并返回偏移与文本；
//   compare_files —— 逐字节比较两个文件，返回大小、首个不同偏移与不同字节数。
// 文件比较按块读取，仅读取扫描窗口内的数据。
#include "cpptools.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace cpptools;

namespace {

/* ---------------- 通用工具 ---------------- */

// 二进制安全读取：不做任何文本转换。
std::vector<unsigned char> read_bytes(const std::string& path) {
  if (path.empty()) throw std::runtime_error("Missing file path");
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("Cannot open file: " + path);
  std::istreambuf_iterator<char> begin(in), end;
  return std::vector<unsigned char>(begin, end);
}

// 参数读取：支持若干常见别名，数值参数也接受数字字符串。
std::string arg_str(const Json& args, std::initializer_list<const char*> names,
                    const std::string& def = "") {
  for (const char* n : names) {
    if (args.has(n) && args.at(n).type == Json::Type::String) return args.at(n).as_string();
  }
  return def;
}

double arg_num(const Json& args, std::initializer_list<const char*> names, double def) {
  for (const char* n : names) {
    if (!args.has(n)) continue;
    const Json& v = args.at(n);
    if (v.type == Json::Type::Number) return v.as_number(def);
    if (v.type == Json::Type::String) {
      try { return std::stod(v.as_string()); } catch (const std::exception&) { /* ignore */ }
    }
  }
  return def;
}

size_t to_size(double v, size_t lo, size_t hi, size_t def) {
  if (v != v || v < 0) return def; // NaN / 负数
  if (v >= static_cast<double>(std::numeric_limits<size_t>::max())) return hi;
  size_t n = static_cast<size_t>(v);
  return std::clamp(n, lo, hi);
}

// 一条连续可打印 ASCII 字符串及其在文件中的起始偏移。
struct AsciiString {
  size_t offset = 0;
  std::string text;
};

// 提取所有长度至少为 minLen 的连续可打印 ASCII（0x20-0x7E）串。
std::vector<AsciiString> extract_strings(const std::vector<unsigned char>& data, size_t minLen) {
  std::vector<AsciiString> out;
  if (minLen == 0) minLen = 1;
  size_t start = 0;
  for (size_t i = 0; i <= data.size(); ++i) {
    if (i < data.size() && data[i] >= 0x20 && data[i] <= 0x7E) continue;
    if (i > start && i - start >= minLen) {
      out.push_back({start, std::string(reinterpret_cast<const char*>(data.data() + start), i - start)});
    }
    start = i + 1;
  }
  return out;
}

Json string_array(const std::vector<AsciiString>& items) {
  Json arr = Json::array();
  for (const auto& s : items) {
    Json j = Json::object();
    j.set("offset", Json::number(static_cast<double>(s.offset)));
    j.set("text", Json::string(s.text));
    arr.arr.push_back(std::move(j));
  }
  return arr;
}

std::string hex_prefix(const std::vector<unsigned char>& data, size_t count = 16) {
  static const char* hex = "0123456789abcdef";
  const size_t n = std::min(count, data.size());
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out += hex[data[i] >> 4];
    out += hex[data[i] & 0x0F];
  }
  return out;
}

bool starts_with(const std::vector<unsigned char>& d, const char* sig, size_t n) {
  if (d.size() < n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (d[i] != static_cast<unsigned char>(sig[i])) return false;
  }
  return true;
}

// 按魔数识别文件类型：ELF / PE / PNG / ZIP / UnityFS / unknown。
std::string detect_type(const std::vector<unsigned char>& d) {
  if (d.size() >= 4 && d[0] == 0x7F && d[1] == 'E' && d[2] == 'L' && d[3] == 'F')
    return "ELF";
  if (starts_with(d, "\x89" "PNG\r\n\x1a\n", 8))
    return "PNG";
  if (d.size() >= 4 && d[0] == 'P' && d[1] == 'K' &&
      ((d[2] == 0x03 && d[3] == 0x04) || (d[2] == 0x05 && d[3] == 0x06) ||
       (d[2] == 0x07 && d[3] == 0x08)))
    return "ZIP";
  if (starts_with(d, "UnityFS", 7))
    return "UnityFS";
  if (d.size() >= 2 && d[0] == 'M' && d[1] == 'Z')
    return "PE";
  return "unknown";
}

/* ---------------- 工具实现 ---------------- */

Json tool_inspect_file(const Json& args) {
  try {
    const std::string path = arg_str(args, {"path", "file", "filePath"});
    const size_t minLen = to_size(arg_num(args, {"minLen", "minimumLength"}, 6), 1, 4096, 6);
    const std::vector<unsigned char> data = read_bytes(path);

    Json out = Json::object();
    out.set("path", Json::string(path));
    out.set("size", Json::number(static_cast<double>(data.size())));
    out.set("magic", Json::string(hex_prefix(data, 16)));
    out.set("fileType", Json::string(detect_type(data)));

    const std::vector<AsciiString> found = extract_strings(data, minLen);
    const size_t limit = std::min<size_t>(40, found.size());
    out.set("strings", string_array(std::vector<AsciiString>(found.begin(), found.begin() + limit)));
    return tool_result_text(out.dump());
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception", true);
  }
}

Json tool_find_strings(const Json& args) {
  try {
    const std::string path = arg_str(args, {"path", "file", "filePath"});
    const std::string substring = arg_str(args, {"substring", "needle", "query"});
    const size_t maxResults = to_size(arg_num(args, {"maxResults", "limit"}, 100), 0, 100000, 100);
    if (maxResults == 0) {
      if (!std::filesystem::is_regular_file(path) || !std::ifstream(path, std::ios::binary))
        return tool_result_text("Error: cannot open file", true);
      return tool_result_text("[]");
    }
    const std::vector<unsigned char> data = read_bytes(path);

    std::vector<AsciiString> matched;
    if (!substring.empty()) {
      const std::vector<AsciiString> all = extract_strings(data, 1);
      for (const auto& s : all) {
        if (s.text.find(substring) != std::string::npos) {
          matched.push_back(s);
          if (matched.size() >= maxResults) break;
        }
      }
    }
    return tool_result_text(string_array(matched).dump());
  } catch (const std::exception& e) {
    return tool_result_text(std::string("Error: ") + e.what(), true);
  } catch (...) {
    return tool_result_text("Error: unknown exception", true);
  }
}

Json tool_compare_files(const Json& args) {
  try {
    const std::string pathA = arg_str(args, {"pathA", "fileA", "a", "path1", "file"});
    const std::string pathB = arg_str(args, {"pathB", "fileB", "b", "path2"});
    const size_t maxBytes = to_size(arg_num(args, {"maxBytes", "limit"}, 1048576.0),
                                    0, std::numeric_limits<size_t>::max(), 1048576);

    namespace fs = std::filesystem;
    if (!fs::is_regular_file(pathA) || !fs::is_regular_file(pathB))
      return tool_result_text("Error: expected two regular files", true);
    std::ifstream a(pathA, std::ios::binary), b(pathB, std::ios::binary);
    if (!a || !b) return tool_result_text("Error: cannot open files", true);
    const auto sizeA = fs::file_size(pathA), sizeB = fs::file_size(pathB);
    const auto longest = std::max(sizeA, sizeB);
    const auto scanLen = std::min<uintmax_t>(longest, maxBytes);
    const auto shared = std::min({sizeA, sizeB, scanLen});
    std::array<char, 65536> left, right;
    uintmax_t firstDiff = scanLen, diffBytes = 0;
    for (uintmax_t pos = 0; pos < shared;) {
      const size_t n = std::min<uintmax_t>(left.size(), shared - pos);
      if (!a.read(left.data(), n) || !b.read(right.data(), n))
        return tool_result_text("Error: incomplete file read", true);
      for (size_t i = 0; i < n; ++i) {
        if (left[i] == right[i]) continue;
        if (!diffBytes) firstDiff = pos + i;
        ++diffBytes;
      }
      pos += n;
    }
    // Unpaired offsets inside the window differ by length alone.
    if (shared < scanLen) {
      if (!diffBytes) firstDiff = shared;
      diffBytes += scanLen - shared;
    }
    if (fs::file_size(pathA) != sizeA || fs::file_size(pathB) != sizeB)
      return tool_result_text("Error: file size changed during comparison", true);

    const bool complete = scanLen == longest;
    // Json::number uses six significant digits. Keep byte counts exact.
    return tool_result_text(
        "{\"sizeA\":" + std::to_string(sizeA) +
        ",\"sizeB\":" + std::to_string(sizeB) +
        ",\"firstDiffOffset\":" + (diffBytes ? std::to_string(firstDiff) : "-1") +
        ",\"diffBytes\":" + std::to_string(diffBytes) +
        ",\"scannedBytes\":" + std::to_string(scanLen) +
        ",\"complete\":" + (complete ? "true" : "false") +
        ",\"identical\":" + (complete && !diffBytes ? "true" : "false") + "}");
  } catch (const std::exception&) {
    return tool_result_text("Error: cannot read files for comparison", true);
  } catch (...) {
    return tool_result_text("Error: unknown exception", true);
  }
}

/* ---------------- JSON Schema ---------------- */

Json str_prop(const char* desc) {
  Json s = Json::object();
  s.set("type", Json::string("string"));
  s.set("description", Json::string(desc));
  return s;
}

Json num_prop(const char* desc) {
  Json s = Json::object();
  s.set("type", Json::string("number"));
  s.set("description", Json::string(desc));
  return s;
}

Json schema_object(std::vector<std::pair<std::string, Json>> props, std::vector<std::string> required) {
  Json s = Json::object();
  s.set("type", Json::string("object"));
  Json p = Json::object();
  for (auto& kv : props) p.set(std::move(kv.first), std::move(kv.second));
  s.set("properties", std::move(p));
  Json req = Json::array();
  for (auto& r : required) req.arr.push_back(Json::string(std::move(r)));
  s.set("required", std::move(req));
  return s;
}

} // namespace

int main(int, char**) {
  std::vector<ToolDef> tools = {
    {"inspect_file",
     "Inspect a file: size, first 16 bytes as hex, magic-detected type and a sample of printable ASCII strings.",
     schema_object(
       {{"path", str_prop("Path of the file to inspect.")},
        {"minLen", num_prop("Minimum printable-ASCII run length, default 6 (at most 40 strings returned).")}},
       {"path"})},
    {"find_strings",
     "Find printable ASCII strings in a file that contain a substring; returns [{offset, text}].",
     schema_object(
       {{"path", str_prop("Path of the file to scan.")},
        {"substring", str_prop("Only return strings containing this substring.")},
        {"maxResults", num_prop("Maximum number of matches, default 100. Zero returns no matches.")}},
       {"path", "substring"})},
    {"compare_files",
     "Compare up to maxBytes. Differences refer to scannedBytes only. identical is true only for a complete match. Check complete before interpreting a matching prefix.",
     schema_object(
       {{"pathA", str_prop("Path of the first file.")},
        {"pathB", str_prop("Path of the second file.")},
        {"maxBytes", num_prop("Maximum number of bytes to scan, default 1048576 (1 MB).")}},
       {"pathA", "pathB"})}
  };

  std::map<std::string, ToolHandler> handlers = {
    {"inspect_file", tool_inspect_file},
    {"find_strings", tool_find_strings},
    {"compare_files", tool_compare_files}
  };

  return mcp_serve("pocket-binaria", "1.0", tools, handlers);
}