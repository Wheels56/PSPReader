#include "zotero_sync.h"
#include "json_lite.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

const char kPrefix[] = "lastPageIndex_u_";

bool IsKey(const std::string &k) {
  if (k.empty() || k.size() > 16)
    return false;
  for (char c : k)
    if (!isalnum((unsigned char)c))
      return false;
  return true;
}

// A CFI fits on one line of the state file and in a JSON string.
bool IsCfiText(const std::string &s) {
  if (s.empty() || s.size() > 512)
    return false;
  for (char c : s)
    if ((unsigned char)c < 0x20 || c == '\t' || c == '"' || c == '\\' ||
        (unsigned char)c >= 0x7F)
      return false;
  return true;
}

} // namespace

std::string PositionSync::SettingName(const std::string &key) {
  return kPrefix + key;
}

std::string PositionSync::SettingsUrl(const ZoteroConfig &c) {
  return std::string(ZoteroApi::kBaseUrl) + "/users/" + c.userId +
         "/settings";
}

std::string PositionSync::SettingUrl(const ZoteroConfig &c,
                                     const std::string &key) {
  return SettingsUrl(c) + "/" + SettingName(key);
}

std::string PositionSync::KeyUrl() {
  return std::string(ZoteroApi::kBaseUrl) + "/keys/current";
}

bool PositionSync::ParseSettings(
    const std::string &json,
    std::map<std::string, std::pair<std::string, int>> &out) {
  out.clear();
  JsonValue v;
  if (!Json::Parse(json.data(), json.size(), v) ||
      v.type != JsonValue::OBJECT)
    return false;
  const size_t n = sizeof kPrefix - 1;
  for (const auto &m : v.members) {
    if (m.first.compare(0, n, kPrefix) != 0)
      continue;
    std::string key = m.first.substr(n);
    const JsonValue *val = m.second.Get("value");
    if (!IsKey(key) || !val || val->type != JsonValue::STRING ||
        !IsCfiText(val->str))
      continue; // PDFs store page numbers
    out[key] = std::make_pair(val->str, (int)m.second.Number("version", 0));
  }
  return true;
}

bool PositionSync::ParseKeyAccess(const std::string &json, bool &canWrite) {
  canWrite = false;
  JsonValue v;
  if (!Json::Parse(json.data(), json.size(), v) ||
      v.type != JsonValue::OBJECT)
    return false;
  const JsonValue *w = v.Path("access.user.write");
  canWrite = w && w->type == JsonValue::BOOL && w->boolean;
  return true;
}

std::string PositionSync::SettingBody(const std::string &cfi, int version) {
  // CFIs that reach here hold no characters needing escapes.
  char b[32];
  snprintf(b, sizeof b, "%d", version < 0 ? 0 : version);
  return "{\"value\":\"" + (IsCfiText(cfi) ? cfi : std::string()) +
         "\",\"version\":" + b + "}";
}

void PositionSync::Merge(
    SyncState &s,
    const std::map<std::string, std::pair<std::string, int>> &remote) {
  // Zotero's listing is the truth, whatever was believed before.
  for (const auto &r : remote) {
    SyncedPosition &p = s.books[r.first];
    p.remote = r.second.first;
    p.remoteVersion = r.second.second;
  }
}

std::string PositionSync::TakeNewer(SyncState &s, const std::string &key) {
  auto it = s.books.find(key);
  if (it == s.books.end())
    return "";
  SyncedPosition &p = it->second;
  if (p.remote.empty() || p.remoteVersion == p.seenVersion)
    return ""; // any other version is a change made elsewhere
  p.seenVersion = p.remoteVersion;
  p.pending.clear(); // Zotero's newer place replaces an unsent one
  return p.remote;
}

bool PositionSync::SetPending(SyncState &s, const std::string &key,
                              const std::string &cfi) {
  if (!IsKey(key) || !IsCfiText(cfi))
    return false;
  SyncedPosition &p = s.books[key];
  if (cfi == p.remote) {
    p.pending.clear();
    return false;
  }
  p.pending = cfi;
  return true;
}

void PositionSync::Sent(SyncState &s, const std::string &key,
                        const std::string &cfi, int version) {
  SyncedPosition &p = s.books[key];
  p.remote = cfi;
  if (version > 0)
    p.remoteVersion = version;
  p.seenVersion = p.remoteVersion; // our own write is not news
  if (p.pending == cfi)
    p.pending.clear();
}

static const char kMagic[] = "PSPReader Zotero positions 1";

std::string PositionSync::Serialize(const SyncState &s) {
  std::string o = std::string(kMagic) + "\n";
  char b[64];
  snprintf(b, sizeof b, "A\t%d\t%d\n", s.accessKnown ? 1 : 0,
           s.canWrite ? 1 : 0);
  o += b;
  for (const auto &e : s.books) {
    const SyncedPosition &p = e.second;
    if (!IsKey(e.first))
      continue;
    snprintf(b, sizeof b, "\t%d\t%d\t", p.remoteVersion, p.seenVersion);
    o += "P\t" + e.first + b + (IsCfiText(p.remote) ? p.remote : "") + "\t" +
         (IsCfiText(p.pending) ? p.pending : "") + "\n";
  }
  return o + "END\n";
}

bool PositionSync::Parse(const std::string &text, SyncState &out) {
  out = SyncState();
  SyncState s;
  size_t start = 0;
  bool first = true, ended = false;
  while (start < text.size() && !ended) {
    size_t nl = text.find('\n', start);
    std::string line = text.substr(start, nl == std::string::npos
                                              ? std::string::npos
                                              : nl - start);
    start = nl == std::string::npos ? text.size() : nl + 1;
    if (first) {
      if (line != kMagic)
        return false;
      first = false;
      continue;
    }
    std::vector<std::string> f;
    size_t a = 0;
    for (;;) {
      size_t t = line.find('\t', a);
      f.push_back(line.substr(a, t == std::string::npos ? std::string::npos
                                                        : t - a));
      if (t == std::string::npos)
        break;
      a = t + 1;
    }
    auto num = [](const std::string &x, int &v) {
      if (x.empty() || x.size() > 9)
        return false;
      for (char c : x)
        if (!isdigit((unsigned char)c))
          return false;
      v = atoi(x.c_str());
      return true;
    };
    int x = 0, y = 0;
    if (f[0] == "END") {
      ended = true;
    } else if (f[0] == "A" && f.size() == 3 && num(f[1], x) && num(f[2], y)) {
      s.accessKnown = x != 0;
      s.canWrite = y != 0;
    } else if (f[0] == "P" && f.size() == 6 && IsKey(f[1]) && num(f[2], x) &&
               num(f[3], y) && (f[4].empty() || IsCfiText(f[4])) &&
               (f[5].empty() || IsCfiText(f[5]))) {
      if (s.books.size() >= 10000)
        return false;
      SyncedPosition &p = s.books[f[1]];
      p.remoteVersion = x;
      p.seenVersion = y;
      p.remote = f[4];
      p.pending = f[5];
    } else if (!line.empty()) {
      return false;
    }
  }
  if (!ended)
    return false;
  out = s;
  return true;
}
