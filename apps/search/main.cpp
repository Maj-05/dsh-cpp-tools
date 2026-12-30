// Pocket Search —— 本地倒排索引 MCP 服务。
// 工具：index_dir（建/更新索引）、forget_dir（移除目录记录）、search（检索）、stats（索引状态）。
// 中文使用 2-gram，英文/数字按词切分；索引持久化到 JSON 文件。
#include "cpptools.h"
#include <filesystem>
#include <unordered_map>
#include <algorithm>
#include <fcntl.h>
#include <sys/stat.h>
#include <limits>
#include <set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif
#include <cmath>
#include <fstream>

using namespace cpptools;
namespace fs = std::filesystem;

struct Posting { std::string docId; int freq = 0; };
struct Doc { std::string id; std::string path; std::string title; std::string snippet; size_t size = 0; };

struct Snapshot {
  std::unordered_map<std::string, std::vector<Posting>> index;
  std::unordered_map<std::string, Doc> docs;
};
static Snapshot current;
static bool damaged = false;
static std::optional<std::string> saved;
static std::string indexFile;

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

static fs::path from_utf8(const std::string& s) {
  return fs::path(std::u8string(s.begin(), s.end()));
}

static std::string utf8(const fs::path& p) {
  auto u = p.u8string();
  return {u.begin(), u.end()};
}

static void check(bool ok) {
  if (!ok) throw std::runtime_error("Invalid index or file");
}

static bool valid_utf8(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i++];
    if (c < 128) continue;
    if (c < 0xc2 || c > 0xf4) return false;
    int n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    if (i + n > s.size()) return false;
    unsigned char first = s[i];
    if ((c == 0xe0 && first < 0xa0) || (c == 0xed && first >= 0xa0) ||
        (c == 0xf0 && first < 0x90) || (c == 0xf4 && first >= 0x90)) return false;
    while (n--) if ((s[i++] & 0xc0) != 0x80) return false;
  }
  return true;
}

static std::string read_checked(const fs::path& p, size_t limit = std::string::npos) {
  auto size = fs::file_size(p);
  check(size <= limit && size <= std::numeric_limits<std::streamsize>::max());
  std::ifstream in(p, std::ios::binary);
  std::string data(size, '\0');
  check(bool(in.read(data.data(), size)) && in.peek() == EOF && !in.bad());
  return data;
}

static std::optional<std::string> disk_index() {
  auto path = from_utf8(indexFile);
  auto status = fs::symlink_status(path);
  if (!fs::exists(status)) return {};
  check(fs::is_regular_file(status));
  return read_checked(path);
}

static Snapshot restore(const std::string& data) {
  check(valid_utf8(data));
  // Accept only the compact docs/index format emitted by this program.
  int depth = 0;
  bool quoted = false;
  for (size_t i = 0; i < data.size(); ++i) {
    char c = data[i];
    if (quoted && c == '\\') ++i;
    else if (c == '"') quoted = !quoted;
    else if (!quoted && (c == '{' || c == '[')) check(++depth <= 4);
    else if (!quoted && (c == '}' || c == ']')) check(--depth >= 0);
  }
  auto root = json_parse(data);
  auto& docs = root.at("docs");
  auto& index = root.at("index");
  check(root.obj.size() == 2 && docs.type == Json::Type::Object &&
        index.type == Json::Type::Object && root.dump() == data);
  Snapshot result;
  for (auto& [id, j] : docs.obj) {
    check(!id.empty() && id.find('\0') == std::string::npos && j.obj.size() == 4 &&
          j.at("id").as_string() == id && j.at("path").as_string() == id &&
          j.at("title").type == Json::Type::String && j.at("snippet").type == Json::Type::String);
    result.docs.emplace(id, Doc{id, id, j.at("title").str, j.at("snippet").str});
  }
  for (auto& [term, list] : index.obj) {
    check(term.size() >= 2 && !list.arr.empty());
    std::set<std::string> seen;
    for (auto& entry : list.arr) {
      auto id = entry.at("id").as_string();
      auto f = entry.at("f").as_number();
      check(entry.obj.size() == 2 && result.docs.contains(id) && seen.insert(id).second &&
            f >= 1 && f <= std::numeric_limits<int>::max() && f == std::floor(f));
      result.index[term].push_back({id, static_cast<int>(f)});
    }
  }
  return result;
}

static void persist(std::string data) {
  auto target = from_utf8(indexFile);
  auto temp = target;
  temp += ".tmp";
  check(disk_index() == saved);
#ifdef _WIN32
  int fd = _wopen(temp.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
  int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
#endif
  check(fd >= 0);
  try {
    size_t done = 0;
    while (done < data.size()) {
      auto len = static_cast<unsigned>(std::min<size_t>(data.size() - done, 65536));
#ifdef _WIN32
      int n = _write(fd, data.data() + done, len);
#else
      auto n = write(fd, data.data() + done, len);
#endif
      if (n <= 0) break;
      done += n;
    }
#ifdef _WIN32
    int flushed = _commit(fd);
    int closed = _close(fd);
#else
    int flushed = fsync(fd);
    int closed = close(fd);
#endif
    check(done == data.size() && flushed == 0 && closed == 0);
    check(disk_index() == saved);
#ifdef _WIN32
    check(MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
#else
    fs::rename(temp, target);
#endif
    saved = std::move(data);
  } catch (...) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    throw;
  }
}

static void add_document(Snapshot& next, const std::string& id, const std::string& path, std::string_view content) {
  Doc d;
  d.id = id; d.path = path;
  d.title = utf8(from_utf8(path).filename());
  d.size = content.size();
  size_t end = std::min<size_t>(160, content.size());
  while (end < content.size() && (content[end] & 0xc0) == 0x80) --end;
  d.snippet = std::string(content.substr(0, end));
  std::replace(d.snippet.begin(), d.snippet.end(), '\n', ' ');
  next.docs[id] = d;
  auto toks = tokenize(content);
  for (const auto& t : toks) {
    if (t.size() < 2) continue; // 过滤单字符噪声
    auto& list = next.index[t];
    auto it = std::find_if(list.begin(), list.end(), [&](const Posting& p) { return p.docId == id; });
    if (it != list.end()) ++it->freq; else list.push_back({id, 1});
  }
}

static std::string serialize(const Snapshot& next) {
  // 持久化索引（简化：文档内容不落盘，只保存索引与文档元信息）
  Json root = Json::object();
  Json docs = Json::object();
  for (const auto& [id, d] : next.docs) {
    Json j = Json::object();
    j.set("id", Json::string(d.id)); j.set("path", Json::string(d.path));
    j.set("title", Json::string(d.title)); j.set("snippet", Json::string(d.snippet));
    docs.obj[id] = std::move(j);
  }
  root.set("docs", std::move(docs));
  Json idx = Json::object();
  for (const auto& [tok, list] : next.index) {
    Json arr = Json::array();
    for (const auto& p : list) {
      Json j = Json::object(); j.set("id", Json::string(p.docId)); j.set("f", Json::number(p.freq));
      arr.arr.push_back(std::move(j));
    }
    idx.obj[tok] = std::move(arr);
  }
  root.set("index", std::move(idx));
  return root.dump();
}

static void retain_postings(Snapshot& next) {
  for (auto& [term, list] : current.index)
    for (auto& post : list)
      if (next.docs.contains(post.docId)) next.index[term].push_back(post);
}

static void commit_snapshot(Snapshot&& next) {
  if (!indexFile.empty()) persist(serialize(next));
  current = std::move(next);
}

static Json refresh(const Json& args) {
  auto dir = args.at("dir").as_string();
  if (dir.empty() || dir.find('\0') != std::string::npos)
    return tool_result_text("Specify a directory", true);
  auto root = fs::canonical(from_utf8(dir));
  check(!args.has("exts") || args.at("exts").type == Json::Type::String);
  check(!args.has("maxFileKB") || args.at("maxFileKB").type == Json::Type::Number);
  auto kb = args.at("maxFileKB").as_number(512);
  check(kb > 0 && kb <= std::numeric_limits<int>::max() / 1024 && kb == std::floor(kb));
  auto maxBytes = static_cast<size_t>(kb) * 1024;
  auto exts = split(args.at("exts").as_string(".txt,.md,.cpp,.h,.js,.ts,.json,.cs,.java,.py,.html,.css,.ini,.cfg"), ',');
  for (auto& e : exts) e = trim(e);
  auto selected = [&](const fs::path& p) {
    return std::find(exts.begin(), exts.end(), utf8(p.extension())) != exts.end();
  };

  Snapshot next;
  for (auto& [id, doc] : current.docs) {
    auto path = from_utf8(id);
    // Older relative IDs have no recorded working directory.
    if (!path.is_absolute()) return tool_result_text("Relative legacy paths: use a new index file", true);
    auto rel = path.lexically_normal().lexically_relative(root);
    if (rel.empty() || *rel.begin() == ".." || !selected(path)) next.docs.emplace(id, doc);
  }
  retain_postings(next);

  size_t count = 0, skipped = 0;
  auto target = indexFile.empty() ? fs::path{} : fs::weakly_canonical(fs::absolute(from_utf8(indexFile)));
  for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
    auto& entry = *it;
    auto& p = entry.path();
#ifdef _WIN32
    auto attr = GetFileAttributesW(p.c_str());
    check(attr != INVALID_FILE_ATTRIBUTES);
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) { it.disable_recursion_pending(); continue; }
#endif
    if (entry.is_symlink() || !entry.is_regular_file() || !selected(p)) continue;
    if (!target.empty() && (p == target || (saved && fs::equivalent(p, target)))) continue;
    if (entry.file_size() > maxBytes) { ++skipped; continue; }
    auto text = read_checked(p, maxBytes);
    auto id = utf8(p);
    check(valid_utf8(id) && valid_utf8(text));
    add_document(next, id, id, text);
    ++count;
  }
  commit_snapshot(std::move(next));
  std::string msg = "Indexed " + std::to_string(count) + " files, skipped " + std::to_string(skipped) +
                    ". Total docs: " + std::to_string(current.docs.size()) +
                    ", tokens: " + std::to_string(current.index.size());
  return tool_result_text(msg);
}

static Json tool_index(const Json& args) {
  if (damaged) return tool_result_text("Invalid or unreadable index. Use a new index file.", true);
  try { return refresh(args); }
  catch (...) { return tool_result_text("Refresh failed. Check directory, UTF-8 files and index permissions. Index unchanged.", true); }
}

static Json tool_forget(const Json& args) {
  if (damaged) return tool_result_text("Invalid or unreadable index", true);
  try {
    const auto dir = args.at("dir").as_string();
    if (args.obj.size() != 1 || dir.empty() || dir.find('\0') != std::string::npos || !valid_utf8(dir))
      return tool_result_text("Specify only dir, an absolute directory path", true);

    // Never resolve links or inspect source files, even for a missing directory.
    auto root = from_utf8(dir);
    if (!root.is_absolute() || std::find(root.begin(), root.end(), fs::path("..")) != root.end())
      return tool_result_text("Use an absolute path without parent traversal", true);
    root = root.lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    if (root == root.root_path())
      return tool_result_text("Cannot forget a filesystem root", true);
#ifdef _WIN32
    if (root.root_name().native().starts_with(L"\\\\") && root.parent_path() == root.root_path())
      return tool_result_text("Cannot forget a share root", true);
#endif

    Snapshot next;
    for (const auto& [id, doc] : current.docs) {
      const auto path = from_utf8(id);
      if (!path.is_absolute())
        return tool_result_text("Relative legacy paths: use a new index file", true);
      const auto rel = path.lexically_normal().lexically_relative(root);
      if (rel.empty() || rel == "." || *rel.begin() == "..") next.docs.emplace(id, doc);
    }
    const auto removed = current.docs.size() - next.docs.size();
    if (removed) {
      retain_postings(next);
      commit_snapshot(std::move(next));
    } else if (!indexFile.empty()) {
      check(disk_index() == saved);
    }
    return tool_result_text("Removed " + std::to_string(removed) + " indexed documents. Total docs: " +
                            std::to_string(current.docs.size()));
  } catch (...) {
    return tool_result_text("Cannot forget directory. Check path and index state.", true);
  }
}

static Json tool_search(const Json& args) {
  if (damaged) return tool_result_text("Invalid or unreadable index", true);
  std::string query = to_lower(trim(args.at("q").as_string()));
  int limit = static_cast<int>(args.at("limit").as_number(10));
  if (query.empty()) return tool_result_text("Empty query", true);
  auto terms = tokenize(query);
  std::unordered_map<std::string, double> score;
  for (const auto& t : terms) {
    auto it = current.index.find(t);
    if (it == current.index.end()) continue;
    // 文档频率越高权重越低（近似 IDF）
    double idf = std::log(1.0 + static_cast<double>(current.docs.size()) / (it->second.size() + 1));
    for (const auto& p : it->second) score[p.docId] += idf * (1.0 + std::log(p.freq));
  }
  std::vector<std::pair<double, std::string>> ranked;
  for (const auto& [id, s] : score) ranked.push_back({s, id});
  std::sort(ranked.begin(), ranked.end(), [](auto& a, auto& b) { return a.first > b.first; });
  Json out = Json::array();
  for (size_t i = 0; i < ranked.size() && static_cast<int>(i) < limit; ++i) {
    const auto& d = current.docs[ranked[i].second];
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
  if (damaged) return tool_result_text("Invalid or unreadable index", true);
  std::string msg = "Documents: " + std::to_string(current.docs.size()) +
                    ", unique tokens: " + std::to_string(current.index.size()) +
                    ", index file: " + (indexFile.empty() ? "(none)" : "(configured)");
  return tool_result_text(msg);
}

static Json schema_str() {
  Json s = Json::object(); s.set("type", Json::string("string")); return s;
}

int main(int argc, char** argv) {
#ifdef _WIN32
  auto wide = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!wide) return 1;
  for (int i = 1; i + 1 < argc; ++i)
    if (std::wstring_view(wide[i]) == L"--index-file") indexFile = utf8(wide[++i]);
  LocalFree(wide);
#else
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--index-file" && i + 1 < argc) indexFile = argv[++i];
  }
#endif
  if (!indexFile.empty()) {
    try {
      saved = disk_index();
      if (saved) current = restore(*saved);
    } catch (...) { damaged = true; }
  }
  std::vector<ToolDef> tools = {
    {"index_dir", "Refresh selected extensions recursively under the specified directory. Supports Chinese 2-gram and ASCII words.", []{
      Json s = Json::object(); s.set("type", Json::string("object"));
      Json props = Json::object();
      Json required = Json::array();
      required.arr.push_back(Json::string("dir"));
      s.set("required", std::move(required));
      props.set("dir", schema_str()); props.set("exts", schema_str()); props.set("maxFileKB", []{Json j=schema_str();j.set("type",Json::string("number"));return j;}());
      s.set("properties", std::move(props)); return s;
    }()},
    {"forget_dir", "Remove all indexed records under one absolute non-root directory, including subdirectories. Match exact case. Source files are untouched.", []{
      Json s = Json::object(); s.set("type", Json::string("object"));
      Json props = Json::object(); props.set("dir", schema_str());
      Json required = Json::array(); required.arr.push_back(Json::string("dir"));
      s.set("properties", std::move(props)); s.set("required", std::move(required));
      s.set("additionalProperties", Json::boolean(false));
      return s;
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
    {"index_dir", tool_index}, {"forget_dir", tool_forget}, {"search", tool_search}, {"stats", tool_stats}
  };
  return mcp_serve("pocket-search", "1.0", tools, handlers);
}
