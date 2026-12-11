#pragma once

// A small JSON reader for API responses (Zotero). It builds a tree of
// JsonValue; malformed input, or nesting deeper than kMaxDepth, fails
// cleanly. No SDL or PSP dependency, so the host tests fuzz it.

#include <stddef.h>
#include <string>
#include <utility>
#include <vector>

struct JsonValue {
  enum Type { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };
  Type type = NUL;
  bool boolean = false;
  double number = 0;
  std::string str;                                     // STRING
  std::vector<JsonValue> items;                        // ARRAY
  std::vector<std::pair<std::string, JsonValue>> members; // OBJECT

  // Member of an object by key, or nullptr (also when this is no object).
  const JsonValue *Get(const char *key) const;
  // Follows a dotted path of object keys: "links.enclosure.length".
  const JsonValue *Path(const char *dotted) const;
  // Typed lookups with a default when missing or of another type.
  std::string String(const char *key, const char *def = "") const;
  double Number(const char *key, double def = 0) const;
};

namespace Json {
const int kMaxDepth = 64;
// Parses text[0..len). On failure returns false and, when err is given,
// describes the problem with its byte offset.
bool Parse(const char *text, size_t len, JsonValue &out,
           std::string *err = nullptr);
} // namespace Json
