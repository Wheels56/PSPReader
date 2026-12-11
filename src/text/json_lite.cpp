#include "json_lite.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

const JsonValue *JsonValue::Get(const char *key) const {
  if (type != OBJECT || !key)
    return nullptr;
  for (const auto &m : members)
    if (m.first == key)
      return &m.second;
  return nullptr;
}

const JsonValue *JsonValue::Path(const char *dotted) const {
  const JsonValue *v = this;
  std::string part;
  for (const char *p = dotted;; p++) {
    if (*p == '.' || *p == '\0') {
      v = v ? v->Get(part.c_str()) : nullptr;
      if (!v || *p == '\0')
        return v;
      part.clear();
    } else {
      part += *p;
    }
  }
}

std::string JsonValue::String(const char *key, const char *def) const {
  const JsonValue *v = Get(key);
  return v && v->type == STRING ? v->str : std::string(def);
}

double JsonValue::Number(const char *key, double def) const {
  const JsonValue *v = Get(key);
  return v && v->type == NUMBER ? v->number : def;
}

namespace {

struct Parser {
  const char *s;
  size_t n, i = 0;
  std::string err;

  Parser(const char *text, size_t len) : s(text), n(len) {}

  bool Fail(const char *what) {
    if (err.empty()) {
      char b[96];
      snprintf(b, sizeof b, "%s at byte %u", what, (unsigned)i);
      err = b;
    }
    return false;
  }

  void Ws() {
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                     s[i] == '\r'))
      i++;
  }

  bool Lit(const char *word) {
    size_t len = strlen(word);
    if (n - i < len || memcmp(s + i, word, len) != 0)
      return Fail("bad literal");
    i += len;
    return true;
  }

  static void PutUtf8(std::string &o, unsigned cp) {
    if (cp < 0x80) {
      o += (char)cp;
    } else if (cp < 0x800) {
      o += (char)(0xC0 | (cp >> 6));
      o += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      o += (char)(0xE0 | (cp >> 12));
      o += (char)(0x80 | ((cp >> 6) & 0x3F));
      o += (char)(0x80 | (cp & 0x3F));
    } else {
      o += (char)(0xF0 | (cp >> 18));
      o += (char)(0x80 | ((cp >> 12) & 0x3F));
      o += (char)(0x80 | ((cp >> 6) & 0x3F));
      o += (char)(0x80 | (cp & 0x3F));
    }
  }

  bool Hex4(unsigned &v) {
    if (n - i < 4)
      return Fail("short \\u escape");
    v = 0;
    for (int k = 0; k < 4; k++) {
      char c = s[i++];
      v <<= 4;
      if (c >= '0' && c <= '9')
        v |= c - '0';
      else if (c >= 'a' && c <= 'f')
        v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        v |= c - 'A' + 10;
      else
        return Fail("bad \\u escape");
    }
    return true;
  }

  bool Str(std::string &o) {
    i++; // opening quote
    while (true) {
      if (i >= n)
        return Fail("unterminated string");
      char c = s[i++];
      if (c == '"')
        return true;
      if ((unsigned char)c < 0x20)
        return Fail("control character in string");
      if (c != '\\') {
        o += c;
        continue;
      }
      if (i >= n)
        return Fail("unterminated escape");
      char e = s[i++];
      switch (e) {
      case '"': o += '"'; break;
      case '\\': o += '\\'; break;
      case '/': o += '/'; break;
      case 'b': o += '\b'; break;
      case 'f': o += '\f'; break;
      case 'n': o += '\n'; break;
      case 'r': o += '\r'; break;
      case 't': o += '\t'; break;
      case 'u': {
        unsigned cp;
        if (!Hex4(cp))
          return false;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          // A high surrogate needs its low half: 𝔊.
          unsigned lo;
          if (n - i < 2 || s[i] != '\\' || s[i + 1] != 'u')
            return Fail("lone surrogate");
          i += 2;
          if (!Hex4(lo) || lo < 0xDC00 || lo > 0xDFFF)
            return Fail("bad surrogate pair");
          cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return Fail("lone surrogate");
        }
        PutUtf8(o, cp);
        break;
      }
      default:
        return Fail("bad escape");
      }
    }
  }

  bool Num(JsonValue &v) {
    size_t start = i;
    if (i < n && s[i] == '-')
      i++;
    if (i >= n || s[i] < '0' || s[i] > '9')
      return Fail("bad number");
    while (i < n && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' ||
                     s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-'))
      i++;
    std::string t(s + start, i - start);
    char *end = nullptr;
    v.type = JsonValue::NUMBER;
    v.number = strtod(t.c_str(), &end);
    if (!end || *end != '\0')
      return Fail("bad number");
    return true;
  }

  bool Value(JsonValue &v, int depth) {
    if (depth > Json::kMaxDepth)
      return Fail("nested too deep");
    Ws();
    if (i >= n)
      return Fail("unexpected end");
    char c = s[i];
    if (c == '{') {
      v.type = JsonValue::OBJECT;
      i++;
      Ws();
      if (i < n && s[i] == '}') {
        i++;
        return true;
      }
      while (true) {
        Ws();
        if (i >= n || s[i] != '"')
          return Fail("expected key");
        std::string key;
        if (!Str(key))
          return false;
        Ws();
        if (i >= n || s[i] != ':')
          return Fail("expected ':'");
        i++;
        v.members.emplace_back(key, JsonValue());
        if (!Value(v.members.back().second, depth + 1))
          return false;
        Ws();
        if (i < n && s[i] == ',') {
          i++;
          continue;
        }
        if (i < n && s[i] == '}') {
          i++;
          return true;
        }
        return Fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.type = JsonValue::ARRAY;
      i++;
      Ws();
      if (i < n && s[i] == ']') {
        i++;
        return true;
      }
      while (true) {
        v.items.emplace_back();
        if (!Value(v.items.back(), depth + 1))
          return false;
        Ws();
        if (i < n && s[i] == ',') {
          i++;
          continue;
        }
        if (i < n && s[i] == ']') {
          i++;
          return true;
        }
        return Fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.type = JsonValue::STRING;
      return Str(v.str);
    }
    if (c == 't') {
      v.type = JsonValue::BOOL;
      v.boolean = true;
      return Lit("true");
    }
    if (c == 'f') {
      v.type = JsonValue::BOOL;
      return Lit("false");
    }
    if (c == 'n') {
      v.type = JsonValue::NUL;
      return Lit("null");
    }
    return Num(v);
  }
};

} // namespace

bool Json::Parse(const char *text, size_t len, JsonValue &out,
                 std::string *err) {
  out = JsonValue();
  if (!text) {
    if (err)
      *err = "no input";
    return false;
  }
  Parser p(text, len);
  bool ok = p.Value(out, 0);
  if (ok) {
    p.Ws();
    if (p.i != p.n)
      ok = p.Fail("trailing data");
  }
  if (!ok) {
    out = JsonValue();
    if (err)
      *err = p.err;
  }
  return ok;
}
