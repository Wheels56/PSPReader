#include "zotero_shelf.h"
#include "json_lite.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <strings.h>

namespace {

bool IsKey(const std::string &k) {
  if (k.empty() || k.size() > 16)
    return false;
  for (char c : k)
    if (!isalnum((unsigned char)c))
      return false;
  return true;
}

// Lower-case title without a leading article, for sorting.
std::string SortKey(const std::string &title) {
  std::string t;
  for (char c : title)
    t += (char)tolower((unsigned char)c);
  static const char *const kArticles[] = {"the ", "a ", "an "};
  for (const char *a : kArticles) {
    size_t n = strlen(a);
    if (t.size() > n && t.compare(0, n, a) == 0)
      return t.substr(n);
  }
  return t;
}

// Tabs and line breaks would break the cache's lines.
std::string Clean(const std::string &s) {
  std::string o = s;
  for (char &c : o)
    if (c == '\t' || c == '\r' || c == '\n')
      c = ' ';
  return o;
}

std::vector<std::string> Split(const std::string &s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    size_t p = s.find(sep, start);
    if (p == std::string::npos) {
      out.push_back(s.substr(start));
      return out;
    }
    out.push_back(s.substr(start, p - start));
    start = p + 1;
  }
}

bool ToInt(const std::string &s, long long &v) {
  if (s.empty() || s.size() > 18)
    return false;
  size_t i = s[0] == '-' ? 1 : 0;
  if (i == s.size())
    return false;
  for (size_t j = i; j < s.size(); j++)
    if (!isdigit((unsigned char)s[j]))
      return false;
  v = strtoll(s.c_str(), nullptr, 10);
  return true;
}

} // namespace

std::string Shelf::Year(const std::string &date) {
  for (size_t i = 0; i + 4 <= date.size(); i++) {
    bool four = true;
    for (size_t j = i; j < i + 4; j++)
      if (!isdigit((unsigned char)date[j]))
        four = false;
    bool before = i == 0 || !isdigit((unsigned char)date[i - 1]);
    bool after = i + 4 == date.size() || !isdigit((unsigned char)date[i + 4]);
    if (four && before && after)
      return date.substr(i, 4);
  }
  return "";
}

void Shelf::FromFilename(const std::string &filename, std::string &title,
                         std::string &creators, std::string &year) {
  std::string name = filename;
  size_t slash = name.find_last_of("/\\");
  if (slash != std::string::npos)
    name = name.substr(slash + 1);
  if (name.size() > 5 &&
      strcasecmp(name.c_str() + name.size() - 5, ".epub") == 0)
    name.resize(name.size() - 5);
  title = name;
  creators.clear();
  year.clear();
  // Zotero names stored files "Creator - Year - Title".
  size_t a = name.find(" - ");
  if (a == std::string::npos)
    return;
  std::string first = name.substr(0, a), rest = name.substr(a + 3);
  size_t b = rest.find(" - ");
  if (b != std::string::npos && b == 4 && Year(rest.substr(0, 4)) == rest.substr(0, 4)) {
    year = rest.substr(0, b);
    rest = rest.substr(b + 3);
  }
  if (rest.empty() || first.empty())
    return;
  creators = first;
  title = rest;
}

ZoteroShelf Shelf::Build(const std::vector<ZoteroCollection> &collections,
                         const std::vector<ZoteroItem> &items,
                         const std::vector<ZoteroAttachment> &epubs,
                         int version) {
  ZoteroShelf s;
  s.version = version;
  s.collections = collections;
  std::stable_sort(s.collections.begin(), s.collections.end(),
                   [](const ZoteroCollection &x, const ZoteroCollection &y) {
                     return SortKey(x.name) < SortKey(y.name);
                   });
  std::map<std::string, const ZoteroItem *> parents;
  for (const ZoteroItem &i : items)
    parents[i.key] = &i;
  for (const ZoteroAttachment &a : epubs) {
    ZoteroBook b;
    b.key = a.key;
    b.md5 = a.md5;
    b.size = a.size;
    b.version = a.version;
    auto p = parents.find(a.parentKey);
    if (p != parents.end() && !p->second->title.empty()) {
      b.title = p->second->title;
      b.creators = p->second->creators;
      b.year = Year(p->second->date);
      b.collections = p->second->collections;
    } else {
      FromFilename(a.filename.empty() ? a.title : a.filename, b.title,
                   b.creators, b.year);
    }
    if (b.title.empty())
      b.title = "Untitled";
    s.books.push_back(b);
  }
  std::stable_sort(s.books.begin(), s.books.end(),
                   [](const ZoteroBook &x, const ZoteroBook &y) {
                     return SortKey(x.title) < SortKey(y.title);
                   });
  return s;
}

std::string Shelf::LocalPath(const std::string &key) {
  return "books/zotero-" + key + ".epub";
}

std::string Shelf::KeyFromPath(const std::string &path) {
  size_t slash = path.find_last_of("/\\");
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  const char *pre = "zotero-";
  if (name.size() < 13 || name.compare(0, 7, pre) != 0 ||
      strcasecmp(name.c_str() + name.size() - 5, ".epub") != 0)
    return "";
  std::string key = name.substr(7, name.size() - 12);
  return IsKey(key) ? key : "";
}

std::vector<int> Shelf::Filter(const ZoteroShelf &shelf, int collection) {
  std::vector<int> out;
  const std::string *want = nullptr;
  if (collection >= 0 && collection < (int)shelf.collections.size())
    want = &shelf.collections[collection].key;
  for (int i = 0; i < (int)shelf.books.size(); i++) {
    const ZoteroBook &b = shelf.books[i];
    if (!want || std::find(b.collections.begin(), b.collections.end(),
                           *want) != b.collections.end())
      out.push_back(i);
  }
  return out;
}

long long Shelf::MinTextChars(long long size) {
  long long n = size > 0 ? size / 1024 : 0;
  return n < 64 ? 64 : n;
}

size_t Shelf::FulltextLimit(long long size) {
  return (size_t)MinTextChars(size) + 8192;
}

EpubFormat Shelf::ClassifyFulltext(const std::string &json, long long size) {
  JsonValue v;
  if (!Json::Parse(json.data(), json.size(), v) || v.type != JsonValue::OBJECT)
    return FORMAT_UNKNOWN;
  long long chars = -1;
  const JsonValue *t = v.Get("totalChars");
  if (t && t->type == JsonValue::NUMBER)
    chars = (long long)t->number;
  const JsonValue *c = v.Get("content");
  if (c && c->type == JsonValue::STRING && (long long)c->str.size() > chars)
    chars = (long long)c->str.size();
  if (chars < 0)
    return FORMAT_UNKNOWN;
  return chars < MinTextChars(size) ? FORMAT_IMAGES : FORMAT_TEXT;
}

void Shelf::CarryFormats(const ZoteroShelf &old, ZoteroShelf &fresh) {
  std::map<std::string, const ZoteroBook *> byKey;
  for (const ZoteroBook &b : old.books)
    byKey[b.key] = &b;
  for (ZoteroBook &b : fresh.books) {
    auto it = byKey.find(b.key);
    if (it != byKey.end() && it->second->formatVersion == b.version) {
      b.format = it->second->format;
      b.formatVersion = it->second->formatVersion;
    }
  }
}

std::string Shelf::FormatSize(long long bytes) {
  char b[32];
  if (bytes < 0)
    return "";
  if (bytes < 1024 * 1024)
    snprintf(b, sizeof b, "%lld KB", bytes == 0 ? 0 : (bytes + 1023) / 1024);
  else
    snprintf(b, sizeof b, "%.1f MB", bytes / (1024.0 * 1024.0));
  return b;
}

static const char kMagic[] = "PSPReader Zotero cache 2";

std::string Shelf::Serialize(const ZoteroShelf &s) {
  std::string o = std::string(kMagic) + "\n";
  char b[64];
  snprintf(b, sizeof b, "V\t%d\n", s.version);
  o += b;
  for (const ZoteroCollection &c : s.collections) {
    snprintf(b, sizeof b, "\t%d\t", c.numItems);
    o += "C\t" + Clean(c.key) + "\t" + Clean(c.parentKey) + b +
         Clean(c.name) + "\n";
  }
  for (const ZoteroBook &k : s.books) {
    std::string colls;
    for (const std::string &c : k.collections)
      colls += (colls.empty() ? "" : ",") + Clean(c);
    snprintf(b, sizeof b, "\t%d\t%lld\t%d\t%d\t", k.version, k.size,
             (int)k.format, k.formatVersion);
    o += "B\t" + Clean(k.key) + b + Clean(k.md5) + "\t" + Clean(k.year) +
         "\t" + colls + "\t" + Clean(k.title) + "\t" + Clean(k.creators) +
         "\n";
  }
  o += "END\n";
  return o;
}

bool Shelf::Parse(const std::string &text, ZoteroShelf &out) {
  out = ZoteroShelf();
  ZoteroShelf s;
  std::vector<std::string> lines = Split(text, '\n');
  if (lines.empty() || lines[0] != kMagic)
    return false;
  bool ended = false;
  for (size_t i = 1; i < lines.size() && !ended; i++) {
    const std::string &line = lines[i];
    if (line.empty())
      continue;
    std::vector<std::string> f = Split(line, '\t');
    long long n = 0, v = 0, fm = 0, fv = 0;
    if (f[0] == "END") {
      ended = true;
    } else if (f[0] == "V" && f.size() == 2 && ToInt(f[1], n)) {
      s.version = (int)n;
    } else if (f[0] == "C" && f.size() == 5 && IsKey(f[1]) &&
               (f[2].empty() || IsKey(f[2])) && ToInt(f[3], n)) {
      if (s.collections.size() >= 2000)
        return false;
      ZoteroCollection c;
      c.key = f[1];
      c.parentKey = f[2];
      c.numItems = (int)n;
      c.name = f[4];
      s.collections.push_back(c);
    } else if (f[0] == "B" && f.size() == 11 && IsKey(f[1]) &&
               ToInt(f[2], v) && ToInt(f[3], n) && ToInt(f[4], fm) &&
               fm >= 0 && fm <= 2 && ToInt(f[5], fv)) {
      if (s.books.size() >= 10000)
        return false;
      ZoteroBook b;
      b.key = f[1];
      b.version = (int)v;
      b.size = n;
      b.format = (EpubFormat)fm;
      b.formatVersion = (int)fv;
      b.md5 = f[6];
      b.year = f[7];
      if (!f[8].empty())
        for (const std::string &c : Split(f[8], ','))
          if (IsKey(c))
            b.collections.push_back(c);
      b.title = f[9];
      b.creators = f[10];
      s.books.push_back(b);
    } else {
      return false;
    }
  }
  if (!ended)
    return false;
  out = s;
  return true;
}
