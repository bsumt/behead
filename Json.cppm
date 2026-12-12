export module Json;
import std;

// (This module was entirely AI generated)
// A small JSON parser (RFC 8259). Enough for clang-scan-deps output and then some.
//
//   auto doc = json::parse(text);               // throws json::ParseError on bad input
//   for (auto& rule : doc.find("rules")->as<json::Array>()) ...

export namespace json {

struct Value;

using Null = std::monostate;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value, std::less<>>;  // std::less<> allows lookup by string_view

struct Value {
  std::variant<Null, bool, double, std::string, Array, Object> data;

  bool isNull() const { return std::holds_alternative<Null>(data); }
  bool isBool() const { return std::holds_alternative<bool>(data); }
  bool isNumber() const { return std::holds_alternative<double>(data); }
  bool isString() const { return std::holds_alternative<std::string>(data); }
  bool isArray() const { return std::holds_alternative<Array>(data); }
  bool isObject() const { return std::holds_alternative<Object>(data); }

  // throws std::bad_variant_access if the type is wrong
  template <class T>
  const T& as() const { return std::get<T>(data); }

  // nullptr if the type is wrong
  template <class T>
  const T* getIf() const { return std::get_if<T>(&data); }

  // object member lookup: nullptr if this isn't an object or the key is missing
  const Value* find(std::string_view key) const {
    auto object = getIf<Object>();
    if (not object) return nullptr;
    auto it = object->find(key);
    return it == object->end() ? nullptr : &it->second;
  }
};

class ParseError : public std::runtime_error {
  public:
    ParseError(const std::string& message, std::size_t offset)
      : std::runtime_error(message + " at offset " + std::to_string(offset)), offset(offset) {}

    std::size_t offset;  // byte offset into the input where parsing failed
};

}  // namespace json

namespace json {

// recursive descent: one parseX function per JSON grammar rule
class Parser {
  public:
    explicit Parser(std::string_view text) : text(text) {}

    Value parseDocument() {
      auto value = parseValue(0);
      skipWhitespace();
      if (not atEnd()) fail("unexpected trailing characters");
      return value;
    }

  private:
    static constexpr int maxDepth = 512;  // guards against stack overflow on [[[[[[...

    std::string_view text;
    std::size_t pos = 0;

    [[noreturn]] void fail(const std::string& message) const { throw ParseError(message, pos); }

    bool atEnd() const { return pos >= text.size(); }
    char peek() const { return atEnd() ? '\0' : text[pos]; }
    static bool isDigit(char c) { return c >= '0' and c <= '9'; }

    void skipWhitespace() {
      while (not atEnd() and (text[pos] == ' ' or text[pos] == '\t' or text[pos] == '\n' or text[pos] == '\r')) {
        ++pos;
      }
    }

    void expect(char c) {
      if (atEnd() or text[pos] != c) fail(std::string("expected '") + c + "'");
      ++pos;
    }

    bool consume(std::string_view literal) {
      if (not text.substr(pos).starts_with(literal)) return false;
      pos += literal.size();
      return true;
    }

    Value parseValue(int depth) {
      if (depth > maxDepth) fail("nesting too deep");
      skipWhitespace();
      if (atEnd()) fail("unexpected end of input");

      switch (peek()) {
        case '{': return parseObject(depth);
        case '[': return parseArray(depth);
        case '"': return Value{parseString()};
        case 't': if (consume("true")) return Value{true}; break;
        case 'f': if (consume("false")) return Value{false}; break;
        case 'n': if (consume("null")) return Value{Null{}}; break;
        default:
          if (peek() == '-' or isDigit(peek())) return Value{parseNumber()};
      }
      fail("unexpected character");
    }

    Value parseObject(int depth) {
      expect('{');
      Object object;
      skipWhitespace();
      if (peek() == '}') {
        ++pos;
        return Value{std::move(object)};
      }
      while (true) {
        skipWhitespace();
        if (peek() != '"') fail("expected string key");
        auto key = parseString();
        skipWhitespace();
        expect(':');
        auto value = parseValue(depth + 1);
        object.insert_or_assign(std::move(key), std::move(value));  // duplicate keys: last one wins
        skipWhitespace();
        if (peek() == ',') {
          ++pos;
          continue;
        }
        expect('}');
        return Value{std::move(object)};
      }
    }

    Value parseArray(int depth) {
      expect('[');
      Array array;
      skipWhitespace();
      if (peek() == ']') {
        ++pos;
        return Value{std::move(array)};
      }
      while (true) {
        array.push_back(parseValue(depth + 1));
        skipWhitespace();
        if (peek() == ',') {
          ++pos;
          continue;
        }
        expect(']');
        return Value{std::move(array)};
      }
    }

    std::string parseString() {
      expect('"');
      std::string out;
      while (true) {
        if (atEnd()) fail("unterminated string");
        char c = text[pos];
        if (c == '"') {
          ++pos;
          return out;
        }
        if (static_cast<unsigned char>(c) < 0x20) fail("unescaped control character in string");
        ++pos;
        if (c != '\\') {
          out += c;
          continue;
        }

        if (atEnd()) fail("unterminated escape");
        switch (text[pos++]) {
          case '"': out += '"'; break;
          case '\\': out += '\\'; break;
          case '/': out += '/'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case 't': out += '\t'; break;
          case 'u': appendUtf8(out, parseUnicodeEscape()); break;
          default:
            --pos;
            fail("invalid escape");
        }
      }
    }

    std::uint32_t parseHex4() {
      if (text.size() - pos < 4) fail("truncated \\u escape");
      std::uint32_t value = 0;
      for (int i = 0; i < 4; ++i) {
        char c = text[pos];
        value <<= 4;
        if (c >= '0' and c <= '9') value |= c - '0';
        else if (c >= 'a' and c <= 'f') value |= c - 'a' + 10;
        else if (c >= 'A' and c <= 'F') value |= c - 'A' + 10;
        else fail("invalid hex digit in \\u escape");
        ++pos;
      }
      return value;
    }

    // \uXXXX, where code points above U+FFFF arrive as a UTF-16 surrogate pair: 😀
    std::uint32_t parseUnicodeEscape() {
      auto codePoint = parseHex4();
      if (codePoint >= 0xD800 and codePoint <= 0xDBFF) {
        if (not consume("\\u")) fail("high surrogate without a low surrogate");
        auto low = parseHex4();
        if (low < 0xDC00 or low > 0xDFFF) fail("invalid low surrogate");
        codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
      } else if (codePoint >= 0xDC00 and codePoint <= 0xDFFF) {
        fail("low surrogate without a high surrogate");
      }
      return codePoint;
    }

    static void appendUtf8(std::string& out, std::uint32_t cp) {
      auto byte = [&](std::uint32_t b) { out += static_cast<char>(b); };
      if (cp < 0x80) {
        byte(cp);
      } else if (cp < 0x800) {
        byte(0xC0 | (cp >> 6));
        byte(0x80 | (cp & 0x3F));
      } else if (cp < 0x10000) {
        byte(0xE0 | (cp >> 12));
        byte(0x80 | ((cp >> 6) & 0x3F));
        byte(0x80 | (cp & 0x3F));
      } else {
        byte(0xF0 | (cp >> 18));
        byte(0x80 | ((cp >> 12) & 0x3F));
        byte(0x80 | ((cp >> 6) & 0x3F));
        byte(0x80 | (cp & 0x3F));
      }
    }

    // validates the JSON number grammar, then lets strtod do the conversion:
    //   -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
    double parseNumber() {
      auto start = pos;
      auto skipDigits = [&] { while (isDigit(peek())) ++pos; };

      if (peek() == '-') ++pos;
      if (peek() == '0') ++pos;
      else if (isDigit(peek())) skipDigits();
      else fail("invalid number");

      if (peek() == '.') {
        ++pos;
        if (not isDigit(peek())) fail("expected digit after '.'");
        skipDigits();
      }
      if (peek() == 'e' or peek() == 'E') {
        ++pos;
        if (peek() == '+' or peek() == '-') ++pos;
        if (not isDigit(peek())) fail("expected digit in exponent");
        skipDigits();
      }

      // strtod rather than from_chars: macOS's system libc++ lacks floating-point from_chars.
      // The copy gives strtod the null terminator it needs; the grammar is already validated.
      auto digits = std::string(text.substr(start, pos - start));
      double value = std::strtod(digits.c_str(), nullptr);
      if (std::isinf(value)) {
        pos = start;
        fail("number out of range");
      }
      return value;
    }
};

}  // namespace json

export namespace json {

Value parse(std::string_view text) {
  return Parser(text).parseDocument();
}

}  // namespace json
