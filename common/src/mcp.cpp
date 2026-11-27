#include "cpptools.h"
#include <iostream>
#include <sstream>
#include <algorithm>

namespace cpptools {

Json tool_result_text(std::string_view text, bool isError) {
  Json content = Json::array();
  Json item = Json::object();
  item.set("type", Json::string("text"));
  item.set("text", Json::string(std::string(text)));
  content.arr.push_back(std::move(item));
  Json result = Json::object();
  result.set("content", std::move(content));
  if (isError) result.set("isError", Json::boolean(true));
  return result;
}

int mcp_serve(std::string_view serverName, std::string_view version,
              const std::vector<ToolDef>& tools,
              const std::map<std::string, ToolHandler>& handlers) {
  // stdout 只输出 JSON-RPC；任何诊断信息走 stderr
  std::cerr << "[mcp] " << serverName << " v" << version << " started\n";
  std::string line;
  while (std::getline(std::cin, line)) {
    if (line.empty()) continue;
    Json req;
    try { req = json_parse(line); }
    catch (const std::exception& e) {
      Json err = Json::object();
      err.set("jsonrpc", Json::string("2.0"));
      err.set("id", Json());
      Json error = Json::object();
      error.set("code", Json::number(-32700));
      error.set("message", Json::string(std::string("Parse error: ") + e.what()));
      err.set("error", std::move(error));
      std::cout << err.dump() << "\n" << std::flush;
      continue;
    }

    const std::string method = req.at("method").as_string();
    const Json id = req.at("id"); // 可能是 null（通知）
    Json response = Json::object();
    response.set("jsonrpc", Json::string("2.0"));
    response.set("id", id);

    if (method == "initialize") {
      Json result = Json::object();
      result.set("protocolVersion", Json::string("2024-11-05"));
      Json caps = Json::object();
      Json toolsCap = Json::object();
      toolsCap.set("listChanged", Json::boolean(false));
      caps.set("tools", std::move(toolsCap));
      result.set("capabilities", std::move(caps));
      Json info = Json::object();
      info.set("name", Json::string(std::string(serverName)));
      info.set("version", Json::string(std::string(version)));
      result.set("serverInfo", std::move(info));
      response.set("result", std::move(result));
    } else if (method == "notifications/initialized" || method.rfind("notifications/", 0) == 0) {
      continue; // 通知无需回复
    } else if (method == "ping") {
      response.set("result", Json::object());
    } else if (method == "tools/list") {
      Json list = Json::array();
      for (const auto& t : tools) {
        Json item = Json::object();
        item.set("name", Json::string(t.name));
        item.set("description", Json::string(t.description));
        item.set("inputSchema", t.inputSchema);
        list.arr.push_back(std::move(item));
      }
      Json result = Json::object();
      result.set("tools", std::move(list));
      response.set("result", std::move(result));
    } else if (method == "tools/call") {
      const Json params = req.at("params");
      const std::string name = params.at("name").as_string();
      Json args = params.has("arguments") ? params.at("arguments") : Json::object();
      auto it = handlers.find(name);
      if (it == handlers.end()) {
        Json error = Json::object();
        error.set("code", Json::number(-32602));
        error.set("message", Json::string("Unknown tool: " + name));
        response.set("error", std::move(error));
      } else {
        try {
          response.set("result", it->second(args));
        } catch (const std::exception& e) {
          response.set("result", tool_result_text(std::string("Error: ") + e.what(), true));
        }
      }
    } else {
      Json error = Json::object();
      error.set("code", Json::number(-32601));
      error.set("message", Json::string("Method not found: " + method));
      response.set("error", std::move(error));
    }
    std::cout << response.dump() << "\n" << std::flush;
  }
  std::cerr << "[mcp] stdin closed, exiting\n";
  return 0;
}

} // namespace cpptools
