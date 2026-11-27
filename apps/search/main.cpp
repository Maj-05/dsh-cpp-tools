// Pocket Search —— 本地倒排索引 MCP 服务。
// 工具：index_dir（建/更新索引）、search（检索）、stats（索引状态）。
// 中文使用 2-gram，英文/数字按词切分；索引持久化到 JSON 文件。
#include "cpptools.h"
#include <filesystem>
#include <unordered_map>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

using namespace cpptools;
namespace fs = std::filesystem;

struct Posting { std::string docId; int freq = 0; };
struct Doc { std::string id; std::string path; std::string title; std::string snippet; size_t size = 0; };

static std::unordered_map<std::string, std::vector<Posting>> g_index;
static std::unordered_map<std::string, Doc> g_docs;
static std::string g_indexFile;

// 简易分词：中文按 2-gram，ASCII 按连续字母数字
static std::vector<std::string> tokenize(std::string_view text) {
  std::vector<std::string> out;
  std::string buf;
  auto flush = [&]() { if (!buf.empty()) { out.push_back(to_lower(buf)); buf.clear(); } };
  size_t i = 0;
  while (i < text.size()) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
      if (std::isalnum(c)) buf += static_cast<char>(c); else flush();
      ++i;
    } else {
      flush();
      // UTF-8：取一个完整字符（3 字节为主，兼容 2/4 字节）
      size_t n = 1;
      if ((c & 0xE0) == 0xC0) n = 2;
      else if ((c & 0xF0) == 0xE0) n = 3;
      else if ((c & 0xF8) == 0xF0) n = 4;
      if (i + n <= text.size()) { buf = std::string(text.substr(i, n)); i += n; }
      else { ++i; }
      // 中日韩字符产生 2-gram：与前一个 CJK 字符组合
      if (out.size() > 0 && buf.size() == 3) {
        const std::string& prev = out.back();
        if (prev.size() == 3 && (unsigned char)prev[0] >= 0xE0) out.push_back(prev + buf);
      }
      out.push_back(buf);
      buf.clear();
    }
  }
  flush();
  return out;
}

static void add_document(const std::string& id, const std::string& path, std::string_view content) {
  Doc d;
  d.id = id; d.path = path;
  d.title = base_name(fs::path(path));
  d.size = content.size();
  d.snippet = std::string(content.substr(0, 160));
  std::replace(d.snippet.begin(), d.snippet.end(), '\n', ' ');
  g_docs[id] = d;
  auto toks = tokenize(content);
  for (const auto& t : toks) {
    if (t.size() < 2) continue; // 过滤单字符噪声
    auto& list = g_index[t];
    auto it = std::find_if(list.begin(), list.end(), [&](const Posting& p) { return p.docId == id; });
    if (it != list.end()) ++it->freq; else list.push_back({id, 1});
  }
}

static Json tool_index(const Json& args) {
  std::string dir = args.at("dir").as_string();
  size_t maxBytes = static_cast<size_t>(args.at("maxFileKB").as_number(512)) * 1024;
  std::string exts = args.at("exts").as_string(".txt,.md,.cpp,.h,.js,.ts,.json,.cs,.java,.py,.html,.css,.ini,.cfg");
  if (dir.empty()) dir = ".";
  auto extList = split(exts, ',');
  for (auto& e : extList) e = trim(e);

  std::error_code ec;
  size_t count = 0, skipped = 0;
  for (fs::recursive_directory_iterator it(dir, ec), end; it != end; it.increment(ec)) {
    if (ec) { skipped++; ec.clear(); continue; }
    if (!it->is_regular_file()) continue;
    auto p = it->path();
    std::string ext = p.extension().string();
    if (std::find(extList.begin(), extList.end(), ext) == extList.end()) continue;
    if (fs::file_size(p, ec) > maxBytes) { skipped++; continue; }
    try {
      add_document(p.string(), p.string(), read_file(p));
      ++count;
    } catch (...) { ++skipped; }
  }
  // 持久化索引（简化：文档内容不落盘，只保存索引与文档元信息）
  Json root = Json::object();
  Json docs = Json::object();
  for (const auto& [id, d] : g_docs) {
    Json j = Json::object();
    j.set("id", Json::string(d.id)); j.set("path", Json::string(d.path));
    j.set("title", Json::string(d.title)); j.set("snippet", Json::string(d.snippet));
    docs.obj[id] = std::move(j);
  }
  root.set("docs", std::move(docs));
  Json idx = Json::object();
  for (const auto& [tok, list] : g_index) {
    Json arr = Json::array();
    for (const auto& p : list) {
      Json j = Json::object(); j.set("id", Json::string(p.docId)); j.set("f", Json::number(p.freq));
      arr.arr.push_back(std::move(j));
    }
    idx.obj[tok] = std::move(arr);
  }
  root.set("index", std::move(idx));
  if (!g_indexFile.empty()) write_file(g_indexFile, root.dump());

  std::string msg = "Indexed " + std::to_string(count) + " files, skipped " + std::to_string(skipped) +
                    ". Total docs: " + std::to_string(g_docs.size()) +
                    ", tokens: " + std::to_string(g_index.size());
  return tool_result_text(msg);
}

static Json tool_search(const Json& args) {
  std::string query = to_lower(trim(args.at("q").as_string()));
  int limit = static_cast<int>(args.at("limit").as_number(10));
  if (query.empty()) return tool_result_text("Empty query", true);
  auto terms = tokenize(query);
  std::unordered_map<std::string, double> score;
  for (const auto& t : terms) {
    auto it = g_index.find(t);
    if (it == g_index.end()) continue;
    // 文档频率越高权重越低（近似 IDF）
    double idf = std::log(1.0 + static_cast<double>(g_docs.size()) / (it->second.size() + 1));
    for (const auto& p : it->second) score[p.docId] += idf * (1.0 + std::log(p.freq));
  }
  std::vector<std::pair<double, std::string>> ranked;
  for (const auto& [id, s] : score) ranked.push_back({s, id});
  std::sort(ranked.begin(), ranked.end(), [](auto& a, auto& b) { return a.first > b.first; });
  Json out = Json::array();
  for (size_t i = 0; i < ranked.size() && static_cast<int>(i) < limit; ++i) {
    const auto& d = g_docs[ranked[i].second];
    Json r = Json::object();
    r.set("score", Json::number(ranked[i].first));
    r.set("title", Json::string(d.title));
    r.set("path", Json::string(d.path));
    r.set("snippet", Json::string(d.snippet));
    out.arr.push_back(std::move(r));
  }
  if (out.arr.empty()) return tool_result_text("No matches for: " + query);
  return tool_result_text(out.dump());
}

static Json tool_stats(const Json&) {
  std::string msg = "Documents: " + std::to_string(g_docs.size()) +
                    ", unique tokens: " + std::to_string(g_index.size()) +
                    ", index file: " + (g_indexFile.empty() ? "(none)" : g_indexFile);
  return tool_result_text(msg);
}

static Json schema_str() {
  Json s = Json::object(); s.set("type", Json::string("string")); return s;
}

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--index-file" && i + 1 < argc) g_indexFile = argv[++i];
  }
  std::vector<ToolDef> tools = {
    {"index_dir", "Index files in a directory (recursive). Supports Chinese 2-gram and ASCII words.", []{
      Json s = Json::object(); s.set("type", Json::string("object"));
      Json props = Json::object();
      props.set("dir", schema_str()); props.set("exts", schema_str()); props.set("maxFileKB", []{Json j=schema_str();j.set("type",Json::string("number"));return j;}());
      s.set("properties", std::move(props)); return s;
    }()},
    {"search", "Full-text search the local index. Returns path, title and snippet ranked by score.", []{
      Json s = Json::object(); s.set("type", Json::string("object"));
      Json props = Json::object();
      props.set("q", schema_str());
      Json lim = schema_str(); lim.set("type", Json::string("number"));
      props.set("limit", std::move(lim));
      s.set("properties", std::move(props)); return s;
    }()},
    {"stats", "Show index statistics.", []{Json s=Json::object();s.set("type",Json::string("object"));return s;}()}
  };
  std::map<std::string, ToolHandler> handlers = {
    {"index_dir", tool_index}, {"search", tool_search}, {"stats", tool_stats}
  };
  return mcp_serve("pocket-search", "1.0", tools, handlers);
}
