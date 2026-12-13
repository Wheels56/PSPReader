#include "calibre_api.h"
#include "epub_cfi.h"
#include "json_lite.h"
#include "net_login.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

const char *const CalibreApi::kDevice = "PSPReader";

namespace {

std::string Trim(const std::string &s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a]))
    a++;
  while (b > a && isspace((unsigned char)s[b - 1]))
    b--;
  return s.substr(a, b - a);
}

std::string Lower(std::string s) {
  for (char &c : s)
    c = (char)tolower((unsigned char)c);
  return s;
}

bool ParseJson(const std::string &json, JsonValue &v) {
  return Json::Parse(json.data(), json.size(), v) &&
         v.type == JsonValue::OBJECT;
}

// "A", "A and B", "A et al.", like the Zotero shelf.
std::string Creators(const JsonValue *authors) {
  std::vector<std::string> names;
  if (authors && authors->type == JsonValue::ARRAY)
    for (const JsonValue &a : authors->items)
      if (a.type == JsonValue::STRING && !a.str.empty() &&
          a.str != "Unknown")
        names.push_back(a.str);
  if (names.empty())
    return "";
  if (names.size() == 1)
    return names[0];
  if (names.size() == 2)
    return names[0] + " and " + names[1];
  return names[0] + " et al.";
}

// The year of an ISO date; calibre marks "no date" as year 101.
std::string YearOf(const std::string &date) {
  std::string y = Shelf::Year(date);
  return y.empty() || y < "1000" ? "" : y;
}

// One CFI step at s[i] ("/4", "/4[id]"): its number, i moved past it.
bool Step(const std::string &s, size_t &i, int &n) {
  if (i >= s.size() || s[i] != '/')
    return false;
  size_t j = i + 1;
  if (j >= s.size() || !isdigit((unsigned char)s[j]))
    return false;
  n = 0;
  while (j < s.size() && isdigit((unsigned char)s[j]))
    n = n * 10 + (s[j++] - '0');
  if (j < s.size() && s[j] == '[') { // id assertion
    size_t close = s.find(']', j);
    if (close == std::string::npos)
      return false;
    j = close + 1;
  }
  i = j;
  return true;
}

} // namespace

bool CalibreApi::ParseConfig(const std::string &text, CalibreConfig &out) {
  out = CalibreConfig();
  std::string server, port;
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
    std::string name = Lower(Trim(line.substr(0, eq)));
    std::string value = Trim(line.substr(eq + 1));
    if (name == "server" || name == "host" || name == "url")
      server = value;
    else if (name == "port")
      port = value;
    else if (name == "library")
      out.library = value;
    else if (name == "username" || name == "user")
      out.username = value;
    else if (name == "password")
      out.password = value;
    else if (name == "wifi") {
      int v = atoi(value.c_str());
      out.wifiProfile = v >= 1 && v <= 10 ? v : 1;
    }
  }
  // server = host, host:port or a URL; a URL's path is kept (a server
  // behind a proxy at /calibre).
  if (server.empty())
    return false;
  if (server.find("://") == std::string::npos)
    server = "http://" + server;
  std::string scheme = Lower(server.substr(0, server.find("://")));
  if (scheme != "http" && scheme != "https")
    return false;
  while (!server.empty() && server.back() == '/')
    server.pop_back();
  size_t hostStart = server.find("://") + 3;
  size_t pathStart = server.find('/', hostStart);
  std::string hostPort = server.substr(hostStart, pathStart - hostStart);
  if (hostPort.empty())
    return false;
  for (char c : hostPort)
    if (!isalnum((unsigned char)c) && c != '.' && c != '-' && c != ':' &&
        c != '_')
      return false; // a typo, or an IPv6 address (not supported)
  if (hostPort.find(':') == std::string::npos) {
    // No port in the address: the port line, else calibre's 8080 (a
    // URL with https keeps the standard port).
    if (!port.empty())
      hostPort += ":" + port;
    else if (scheme == "http")
      hostPort += ":8080";
    server = server.substr(0, hostStart) + hostPort +
             (pathStart == std::string::npos ? "" : server.substr(pathStart));
  }
  out.baseUrl = server;
  return true;
}

std::string CalibreApi::Encode(const std::string &s) {
  static const char *hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

std::string CalibreApi::LibraryInfoUrl(const CalibreConfig &c) {
  return c.baseUrl + "/ajax/library-info";
}

std::string CalibreApi::SearchUrl(const CalibreConfig &c,
                                  const std::string &lib, int offset,
                                  int num) {
  return c.baseUrl + "/ajax/search/" + Encode(lib) +
         "?query=formats%3AEPUB&sort=sort&sort_order=asc&num=" +
         std::to_string(num) + "&offset=" + std::to_string(offset);
}

std::string CalibreApi::BooksUrl(const CalibreConfig &c,
                                 const std::string &lib,
                                 const std::vector<int> &ids) {
  std::string list;
  for (int id : ids)
    list += (list.empty() ? "" : ",") + std::to_string(id);
  return c.baseUrl + "/ajax/books/" + Encode(lib) + "?ids=" + list;
}

std::string CalibreApi::DownloadUrl(const CalibreConfig &c,
                                    const std::string &lib, int id) {
  return c.baseUrl + "/get/EPUB/" + std::to_string(id) + "/" + Encode(lib);
}

std::string CalibreApi::GetPositionUrl(const CalibreConfig &c,
                                       const std::string &lib, int id) {
  return c.baseUrl + "/book-get-last-read-position/" + Encode(lib) + "/" +
         std::to_string(id) + "-EPUB";
}

std::string CalibreApi::SetPositionUrl(const CalibreConfig &c,
                                       const std::string &lib, int id) {
  return c.baseUrl + "/book-set-last-read-position/" + Encode(lib) + "/" +
         std::to_string(id) + "/EPUB";
}

std::vector<std::string> CalibreApi::Headers(const CalibreConfig &c) {
  std::vector<std::string> h;
  if (!c.username.empty())
    h.push_back(std::string(kLoginHeader) + c.username + ":" + c.password);
  return h;
}

bool CalibreApi::PickLibrary(const std::string &json,
                             const std::string &wanted, std::string &lib,
                             std::string &err) {
  JsonValue v;
  if (!ParseJson(json, v)) {
    err = "Unexpected reply from the Calibre server";
    return false;
  }
  const JsonValue *map = v.Get("library_map");
  if (wanted.empty()) {
    lib = v.String("default_library");
    if (lib.empty() && map && map->type == JsonValue::OBJECT &&
        !map->members.empty())
      lib = map->members[0].first;
    if (lib.empty())
      err = "The Calibre server has no library";
    return !lib.empty();
  }
  // Calibre names libraries by folder ("Calibre Library") and ids them
  // with underscores ("Calibre_Library"): accept either, any case.
  if (map && map->type == JsonValue::OBJECT)
    for (const auto &m : map->members)
      if (Lower(m.first) == Lower(wanted) ||
          (m.second.type == JsonValue::STRING &&
           Lower(m.second.str) == Lower(wanted))) {
        lib = m.first;
        return true;
      }
  err = "No library called \"" + wanted + "\" on the Calibre server";
  return false;
}

bool CalibreApi::ParseSearch(const std::string &json, std::vector<int> &ids,
                             int &total) {
  JsonValue v;
  if (!ParseJson(json, v))
    return false;
  const JsonValue *list = v.Get("book_ids");
  if (!list || list->type != JsonValue::ARRAY)
    return false;
  total = (int)v.Number("total_num", 0);
  for (const JsonValue &id : list->items)
    if (id.type == JsonValue::NUMBER && id.number > 0)
      ids.push_back((int)id.number);
  return true;
}

bool CalibreApi::ParseBooks(const std::string &json,
                            const std::vector<int> &ids,
                            std::vector<ZoteroBook> &books,
                            std::vector<ZoteroCollection> &tags) {
  JsonValue v;
  if (!ParseJson(json, v))
    return false;
  for (int id : ids) {
    const JsonValue *b = v.Get(std::to_string(id).c_str());
    if (!b || b->type != JsonValue::OBJECT)
      continue; // deleted since the search
    bool epub = false;
    if (const JsonValue *f = b->Get("formats"))
      if (f->type == JsonValue::ARRAY)
        for (const JsonValue &x : f->items)
          epub = epub || Lower(x.str) == "epub";
    if (!epub)
      continue;
    ZoteroBook book;
    book.key = std::to_string(id);
    book.title = b->String("title");
    if (book.title.empty())
      book.title = "Untitled";
    book.creators = Creators(b->Get("authors"));
    book.year = YearOf(b->String("pubdate"));
    if (const JsonValue *size = b->Path("format_metadata.epub.size"))
      if (size->type == JsonValue::NUMBER)
        book.size = (long long)size->number;
    // md5 marks a file that can be downloaded (ZoteroBook::Uploaded):
    // calibre always has it, so it holds the change time instead.
    book.md5 = b->String("last_modified", "calibre");
    if (book.md5.empty())
      book.md5 = "calibre";
    if (const JsonValue *t = b->Get("tags"))
      if (t->type == JsonValue::ARRAY)
        for (const JsonValue &tag : t->items) {
          if (tag.type != JsonValue::STRING || tag.str.empty())
            continue;
          book.collections.push_back(tag.str);
          bool known = false;
          for (const ZoteroCollection &c : tags)
            known = known || c.key == tag.str;
          if (!known) {
            ZoteroCollection c;
            c.key = c.name = tag.str;
            tags.push_back(c);
          }
        }
    books.push_back(book);
  }
  return true;
}

ZoteroShelf CalibreApi::MakeShelf(std::vector<ZoteroBook> books,
                                  std::vector<ZoteroCollection> tags) {
  ZoteroShelf s;
  std::stable_sort(tags.begin(), tags.end(),
            [](const ZoteroCollection &a, const ZoteroCollection &b) {
              return Lower(a.name) < Lower(b.name);
            });
  for (ZoteroCollection &t : tags) {
    t.numItems = 0;
    for (const ZoteroBook &b : books)
      t.numItems += (int)std::count(b.collections.begin(),
                                    b.collections.end(), t.key);
  }
  s.collections = tags;
  s.books = books;
  return s;
}

std::string CalibreApi::LocalPath(int id) {
  return "books/calibre-" + std::to_string(id) + ".epub";
}

int CalibreApi::IdFromPath(const std::string &path) {
  size_t slash = path.find_last_of('/');
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  const std::string pre = "calibre-", ext = ".epub";
  if (name.size() <= pre.size() + ext.size() ||
      name.compare(0, pre.size(), pre) != 0 ||
      name.compare(name.size() - ext.size(), ext.size(), ext) != 0)
    return -1;
  std::string digits =
      name.substr(pre.size(), name.size() - pre.size() - ext.size());
  if (digits.empty() || digits.size() > 9)
    return -1;
  for (char c : digits)
    if (!isdigit((unsigned char)c))
      return -1;
  return atoi(digits.c_str());
}

bool CalibreApi::ParsePositions(const std::string &json,
                                std::vector<CalibrePosition> &out) {
  out.clear();
  JsonValue v;
  if (!ParseJson(json, v))
    return false;
  // {"12:EPUB": [{device, cfi, epoch, pos_frac, ...}, ...]}
  for (const auto &m : v.members) {
    if (m.second.type != JsonValue::ARRAY)
      continue;
    for (const JsonValue &e : m.second.items) {
      if (e.type != JsonValue::OBJECT)
        continue;
      CalibrePosition p;
      p.device = e.String("device");
      p.cfi = e.String("cfi");
      p.fraction = e.Number("pos_frac", -1);
      if (p.fraction > 1)
        p.fraction = 1;
      p.epoch = e.Number("epoch", 0);
      if (!p.cfi.empty() || p.fraction >= 0)
        out.push_back(p);
    }
  }
  return true;
}

const CalibrePosition *
CalibreApi::Newest(const std::vector<CalibrePosition> &all,
                   const std::string &notDevice) {
  const CalibrePosition *best = nullptr;
  for (const CalibrePosition &p : all)
    if (p.device != notDevice && (!best || p.epoch > best->epoch))
      best = &p;
  return best;
}

double CalibreApi::NewestEpoch(const std::vector<CalibrePosition> &all) {
  double e = 0;
  for (const CalibrePosition &p : all)
    e = std::max(e, p.epoch);
  return e;
}

std::string CalibreApi::PositionJson(const std::string &cfi,
                                     double fraction) {
  std::string q;
  for (char c : cfi) {
    if (c == '"' || c == '\\')
      q += '\\';
    q += c;
  }
  char frac[32];
  snprintf(frac, sizeof frac, "%.4f",
           std::min(1.0, std::max(0.0, fraction < 0 ? 0.0 : fraction)));
  return std::string("{\"device\":\"") + kDevice + "\",\"cfi\":\"" + q +
         "\",\"pos_frac\":" + frac + "}";
}

std::string CalibreApi::ToPspCfi(const std::string &calibreCfi) {
  std::string s = Trim(calibreCfi);
  if (s.compare(0, 8, "epubcfi(") != 0 || s.back() != ')')
    return "";
  s = s.substr(8, s.size() - 9);
  // Spatial (@x:y) and temporal (~t) parts mean nothing to PSPReader.
  size_t extra = s.find_first_of("@~");
  if (extra != std::string::npos)
    s = s.substr(0, extra);
  size_t i = 0;
  int spine = 0, root = 0;
  if (!Step(s, i, spine) || spine < 2 || spine % 2 != 0)
    return "";
  std::string inner;
  if (i < s.size()) {
    if (!Step(s, i, root) || root != 2)
      return "";
    inner = s.substr(i);
  }
  EpubCfi cfi;
  if (!Cfi::Parse("/6/" + std::to_string(spine) + "!" + inner, cfi))
    return "";
  return Cfi::Format(cfi);
}

std::string CalibreApi::FromPspCfi(const std::string &pspCfi) {
  EpubCfi cfi;
  if (!Cfi::Parse(pspCfi, cfi) || cfi.itemref < 0)
    return "";
  std::string s = "epubcfi(/" + std::to_string(2 * (cfi.itemref + 1));
  if (!cfi.path.empty()) {
    s += "/2";
    for (int step : cfi.path)
      s += "/" + std::to_string(step);
    if (cfi.path.back() % 2 == 1)
      s += ":" + std::to_string(cfi.offset);
  }
  return s + ")";
}
