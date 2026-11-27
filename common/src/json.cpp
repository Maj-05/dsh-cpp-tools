#include "cpptools.h"
#include <sstream>
#include <stdexcept>
#include <cctype>

namespace cpptools {

const Json& Json::at(std::string_view key) const {
  static const Json null;
  if (type != Type::Object) return null;
  auto it = obj.find(std::string(key));
  return it == obj.end() ? null : it->second;
}
std::string Json::as_string(std::string_view def) const {
  return type == Type::String ? str : std::string(def);
}
double Json::as_number(double def) const {
  return type == Type::Number ? num : def;
}
bool Json::as_bool(bool def) const {
  return type == Type::Bool ? b : def;
}
Json Json::object() { Json j; j.type = Type::Object; return j; }
Json Json::array()  { Json j; j.type = Type::Array;  return j; }
Json Json::string(std::string s) { Json j; j.type = Type::String; j.str = std::move(s); return j; }
Json Json::number(double n) { Json j; j.type = Type::Number; j.num = n; return j; }
Json Json::boolean(bool v) { Json j; j.type = Type::Bool; j.b = v; return j; }
Json& Json::set(std::string key, Json value) { obj[std::move(key)] = std::move(value); return *this; }

std::string json_escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (c < 0x20) {
          static const char* hex = "0123456789abcdef";
          out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15];
        } else out += static_cast<char>(c);
    }
  }
  return out;
}

std::string Json::dump() const {
  switch (type) {
    case Type::Null: return "null";
    case Type::Bool: return b ? "true" : "false";
    case Type::Number: {
      std::ostringstream os; os << num; return os.str();
    }
    case Type::String: return "\"" + json_escape(str) + "\"";
    case Type::Array: {
      std::string out = "[";
      for (size_t i = 0; i < arr.size(); ++i) { if (i) out += ','; out += arr[i].dump(); }
      return out + "]";
    }
    case Type::Object: {
      std::string out = "{";
      bool first = true;
      for (const auto& [k, v] : obj) {
        if (!first) out += ',';
        first = false;
        out += "\"" + json_escape(k) + "\":" + v.dump();
      }
      return out + "}";
    }
  }
  return "null";
}

/* ---------------- 递归下降解析器 ---------------- */
namespace {
struct Parser {
  std::string_view s; size_t i = 0;

  [[noreturn]] void fail(std::string_view msg) const {
    throw std::runtime_error(std::string(msg) + " at byte " + std::to_string(i));
  }
  void ws() { while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i; }
  char peek() { ws(); return i < s.size() ? s[i] : '\0'; }
  char get() { ws(); return i < s.size() ? s[i++] : '\0'; }

  Json value() {
    char c = peek();
    if (c == '{') return object();
    if (c == '[') return array();
    if (c == '"') return Json::string(string());
    if (c == 't') { expect("true"); return Json::boolean(true); }
    if (c == 'f') { expect("false"); return Json::boolean(false); }
    if (c == 'n') { expect("null"); return Json(); }
    return number();
  }
  void expect(std::string_view lit) {
    if (s.substr(i, lit.size()) != lit) fail("invalid literal");
    i += lit.size();
  }
  std::string string() {
    if (get() != '"') fail("expected string");
    std::string out;
    while (i < s.size()) {
      char c = s[i++];
      if (c == '"') return out;
      if (c == '\\') {
        if (i >= s.size()) fail("bad escape");
        char e = s[i++];
        switch (e) {
          case '"': out += '"'; break;
          case '\\': out += '\\'; break;
          case '/': out += '/'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case 't': out += '\t'; break;
          case 'u': {
            if (i + 4 > s.size()) fail("bad unicode escape");
            unsigned code = 0;
            for (int k = 0; k < 4; ++k) {
              char h = s[i++]; code <<= 4;
              if (h >= '0' && h <= '9') code |= h - '0';
              else if (h >= 'a' && h <= 'f') code |= h - 'a' + 10;
              else if (h >= 'A' && h <= 'F') code |= h - 'A' + 10;
              else fail("bad hex");
            }
            // 基本多文种平面直接编码为 UTF-8；代理对留作原始字节处理
            if (code <= 0x7F) out += static_cast<char>(code);
            else if (code <= 0x7FF) { out += static_cast<char>(0xC0 | (code >> 6)); out += static_cast<char>(0x80 | (code & 0x3F)); }
            else { out += static_cast<char>(0xE0 | (code >> 12)); out += static_cast<char>(0x80 | ((code >> 6) & 0x3F)); out += static_cast<char>(0x80 | (code & 0x3F)); }
            break;
          }
          default: fail("bad escape char");
        }
      } else out += c;
    }
    fail("unterminated string");
  }
  Json number() {
    size_t start = i;
    if (peek() == '-') ++i;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    if (i < s.size() && s[i] == '.') { ++i; while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i; }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
      ++i; if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
      while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    if (start == i) fail("expected number");
    return Json::number(std::stod(std::string(s.substr(start, i - start))));
  }
  Json array() {
    get(); // [
    Json j = Json::array();
    if (peek() == ']') { ++i; return j; }
    while (true) {
      j.arr.push_back(value());
      char c = get();
      if (c == ']') break;
      if (c != ',') fail("expected ',' or ']'");
    }
    return j;
  }
  Json object() {
    get(); // {
    Json j = Json::object();
    if (peek() == '}') { ++i; return j; }
    while (true) {
      if (peek() != '"') fail("expected object key");
      std::string k = string();
      if (get() != ':') fail("expected ':'");
      j.obj[k] = value();
      char c = get();
      if (c == '}') break;
      if (c != ',') fail("expected ',' or '}'");
    }
    return j;
  }
};
} // namespace

Json json_parse(std::string_view text) {
  Parser p{text};
  Json v = p.value();
  p.ws();
  if (p.i != text.size()) p.fail("trailing data");
  return v;
}

} // namespace cpptools
