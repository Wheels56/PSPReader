#include "zotero_api.h"
#include "json_lite.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <strings.h>

const char *const ZoteroApi::kBaseUrl = "https://api.zotero.org";

bool ZoteroAttachment::IsEpub() const {
  if (contentType == "application/epub+zip")
    return true;
  size_t n = filename.size();
  if (n < 5)
    return false;
  std::string ext = filename.substr(n - 5);
  for (char &c : ext)
    c = (char)tolower((unsigned char)c);
  return ext == ".epub";
}

static std::string Trim(const std::string &s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a]))
    a++;
  while (b > a && isspace((unsigned char)s[b - 1]))
    b--;
  return s.substr(a, b - a);
}

bool ZoteroApi::ParseConfig(const std::string &text, ZoteroConfig &out) {
  out = ZoteroConfig();
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos)
      nl = text.size();
    std::string line = Trim(text.substr(pos, nl - pos));
    pos = nl + 1;
    if (line.empty() || line[0] == '#')
      continue;
    size_t eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    std::string name = Trim(line.substr(0, eq));
    std::string value = Trim(line.substr(eq + 1));
    for (char &c : name)
      c = (char)tolower((unsigned char)c);
    if (name == "key" || name == "apikey" || name == "api_key") {
      out.apiKey = value;
    } else if (name == "user" || name == "userid" || name == "user_id") {
      // Digits only: it goes into a URL path.
      std::string d;
      for (char c : value)
        if (isdigit((unsigned char)c))
          d += c;
      out.userId = d;
    } else if (name == "wifi") {
      int v = atoi(value.c_str());
      out.wifiProfile = v >= 1 && v <= 10 ? v : 1;
    } else if (name == "selftest") {
      int v = atoi(value.c_str());
      out.selfTest = v >= 0 && v <= 2 ? v : 0;
    }
  }
  // API keys are letters and digits; anything else is a paste mistake.
  for (char c : out.apiKey)
    if (!isalnum((unsigned char)c))
      out.apiKey.clear();
  return out.Valid();
}

static std::string Page(int start, int limit) {
  if (start < 0)
    start = 0;
  if (limit < 1 || limit > 100)
    limit = 100;
  char b[48];
  snprintf(b, sizeof b, "start=%d&limit=%d", start, limit);
  return b;
}

std::string ZoteroApi::AttachmentsUrl(const ZoteroConfig &c, int start,
                                      int limit) {
  return std::string(kBaseUrl) + "/users/" + c.userId +
         "/items?itemType=attachment&format=json&" + Page(start, limit);
}

std::string ZoteroApi::TopItemsUrl(const ZoteroConfig &c, int start,
                                   int limit) {
  return std::string(kBaseUrl) + "/users/" + c.userId +
         "/items/top?format=json&" + Page(start, limit);
}

std::string ZoteroApi::CollectionsUrl(const ZoteroConfig &c, int start,
                                      int limit) {
  return std::string(kBaseUrl) + "/users/" + c.userId +
         "/collections?format=json&" + Page(start, limit);
}

std::string ZoteroApi::FileUrl(const ZoteroConfig &c,
                               const std::string &itemKey) {
  return std::string(kBaseUrl) + "/users/" + c.userId + "/items/" + itemKey +
         "/file";
}

std::string ZoteroApi::FulltextUrl(const ZoteroConfig &c,
                                   const std::string &itemKey) {
  return std::string(kBaseUrl) + "/users/" + c.userId + "/items/" + itemKey +
         "/fulltext";
}

std::vector<std::string> ZoteroApi::Headers(const ZoteroConfig &c) {
  std::vector<std::string> h;
  h.push_back("Zotero-API-Version: 3");
  if (!c.apiKey.empty())
    h.push_back("Zotero-API-Key: " + c.apiKey);
  return h;
}

static bool ParseArray(const std::string &json, JsonValue &root) {
  return Json::Parse(json.data(), json.size(), root) &&
         root.type == JsonValue::ARRAY;
}

bool ZoteroApi::ParseAttachments(const std::string &json,
                                 std::vector<ZoteroAttachment> &out) {
  out.clear();
  JsonValue root;
  if (!ParseArray(json, root))
    return false;
  for (const JsonValue &it : root.items) {
    const JsonValue *d = it.Get("data");
    if (!d || d->String("itemType") != "attachment")
      continue;
    ZoteroAttachment a;
    a.key = d->String("key", it.String("key").c_str());
    a.parentKey = d->String("parentItem");
    a.title = d->String("title");
    a.filename = d->String("filename");
    a.contentType = d->String("contentType");
    a.md5 = d->String("md5");
    a.version = (int)d->Number("version", it.Number("version"));
    const JsonValue *len = it.Path("links.enclosure.length");
    if (len && len->type == JsonValue::NUMBER)
      a.size = (long long)len->number;
    if (!a.key.empty())
      out.push_back(a);
  }
  return true;
}

std::string ZoteroApi::CreatorSummary(const JsonValue *creators) {
  if (!creators || creators->type != JsonValue::ARRAY)
    return "";
  // Authors first; editors only when there are no authors.
  std::vector<std::string> names, editors;
  for (const JsonValue &c : creators->items) {
    std::string n = c.String("lastName");
    if (n.empty())
      n = c.String("name");
    if (n.empty())
      continue;
    (c.String("creatorType") == "editor" ? editors : names).push_back(n);
  }
  if (names.empty())
    names = editors;
  if (names.empty())
    return "";
  if (names.size() == 1)
    return names[0];
  if (names.size() == 2)
    return names[0] + " and " + names[1];
  return names[0] + " et al.";
}

bool ZoteroApi::ParseItems(const std::string &json,
                           std::vector<ZoteroItem> &out) {
  out.clear();
  JsonValue root;
  if (!ParseArray(json, root))
    return false;
  for (const JsonValue &it : root.items) {
    const JsonValue *d = it.Get("data");
    if (!d)
      continue;
    ZoteroItem z;
    z.key = d->String("key", it.String("key").c_str());
    z.itemType = d->String("itemType");
    z.title = d->String("title");
    z.date = d->String("date");
    z.version = (int)d->Number("version", it.Number("version"));
    z.creators = CreatorSummary(d->Get("creators"));
    const JsonValue *cols = d->Get("collections");
    if (cols && cols->type == JsonValue::ARRAY)
      for (const JsonValue &c : cols->items)
        if (c.type == JsonValue::STRING)
          z.collections.push_back(c.str);
    if (!z.key.empty())
      out.push_back(z);
  }
  return true;
}

bool ZoteroApi::ParseCollections(const std::string &json,
                                 std::vector<ZoteroCollection> &out) {
  out.clear();
  JsonValue root;
  if (!ParseArray(json, root))
    return false;
  for (const JsonValue &it : root.items) {
    const JsonValue *d = it.Get("data");
    if (!d)
      continue;
    ZoteroCollection c;
    c.key = d->String("key", it.String("key").c_str());
    c.name = d->String("name");
    const JsonValue *parent = d->Get("parentCollection");
    if (parent && parent->type == JsonValue::STRING)
      c.parentKey = parent->str; // false when top-level
    const JsonValue *meta = it.Get("meta");
    if (meta)
      c.numItems = (int)meta->Number("numItems");
    if (!c.key.empty())
      out.push_back(c);
  }
  return true;
}

void ZoteroApi::KeepInLibrary(const std::vector<ZoteroItem> &items,
                              std::vector<ZoteroAttachment> &attachments) {
  std::set<std::string> present;
  for (const ZoteroItem &i : items)
    present.insert(i.key);
  std::vector<ZoteroAttachment> kept;
  for (const ZoteroAttachment &a : attachments)
    if (a.parentKey.empty() || present.count(a.parentKey))
      kept.push_back(a);
  attachments.swap(kept);
}

std::string ZoteroApi::Header(const std::string &raw, const char *name) {
  size_t nlen = strlen(name);
  size_t pos = 0;
  std::string found;
  while (pos < raw.size()) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos)
      nl = raw.size();
    std::string line = raw.substr(pos, nl - pos);
    pos = nl + 1;
    if (line.size() > nlen && line[nlen] == ':' &&
        strncasecmp(line.c_str(), name, nlen) == 0)
      found = Trim(line.substr(nlen + 1)); // last one wins (redirects)
  }
  return found;
}

int ZoteroApi::HeaderInt(const std::string &raw, const char *name, int def) {
  std::string v = Header(raw, name);
  if (v.empty() || !isdigit((unsigned char)v[0]))
    return def;
  return atoi(v.c_str());
}
