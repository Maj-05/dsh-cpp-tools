// Pocket Tools 公共库 —— C++20，零第三方依赖。
// 为三个 MCP 应用（search / binaria / convert）提供：
//   1) 极简 JSON 解析与序列化
//   2) MCP stdio 协议（JSON-RPC 2.0 + tools/list + tools/call）
//   3) 文件系统与字符串工具
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <optional>
#include <filesystem>
#include <functional>
#include <cstdint>

namespace cpptools {

/* ---------------- JSON ---------------- */
struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool b = false;
  double num = 0;
  std::string str;
  std::vector<Json> arr;
  std::map<std::string, Json> obj;

  bool is_null() const { return type == Type::Null; }
  bool has(std::string_view key) const { return type == Type::Object && obj.find(std::string(key)) != obj.end(); }
  const Json& at(std::string_view key) const;
  std::string as_string(std::string_view def = "") const;
  double as_number(double def = 0) const;
  bool as_bool(bool def = false) const;
  const std::vector<Json>& as_array() const { return arr; }

  static Json object();
  static Json array();
  static Json string(std::string s);
  static Json number(double n);
  static Json boolean(bool v);
  Json& set(std::string key, Json value);

  std::string dump() const;
};

// 解析失败抛出 std::runtime_error，消息含位置
Json json_parse(std::string_view text);
std::string json_escape(std::string_view s);

/* ---------------- MCP stdio ---------------- */
struct ToolDef {
  std::string name;
  std::string description;
  Json inputSchema; // JSON Schema object
};

using ToolHandler = std::function<Json(const Json& args)>;

// 运行标准 MCP stdio 循环：从 stdin 逐行读 JSON-RPC，输出到 stdout。
// 仅实现 tools/list 与 tools/call（initialization 握手会返回基础 capabilities）。
int mcp_serve(std::string_view serverName, std::string_view version,
              const std::vector<ToolDef>& tools,
              const std::map<std::string, ToolHandler>& handlers);

// 构造一个文本结果（MCP tools/call 返回格式）
Json tool_result_text(std::string_view text, bool isError = false);

/* ---------------- 字符串 / 文件 ---------------- */
std::string to_lower(std::string s);
std::string trim(std::string_view s);
std::vector<std::string> split(std::string_view s, char delim);
std::string read_file(const std::filesystem::path& p);
bool write_file(const std::filesystem::path& p, std::string_view content);
std::string base_name(const std::filesystem::path& p);

} // namespace cpptools
