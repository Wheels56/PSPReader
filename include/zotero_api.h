#pragma once

// Zotero Web API v3: the config file, request URLs and response parsing.
// Pure functions with no network or PSP dependency, so the host tests
// cover them; zotero_client.cpp does the networking.

#include <string>
#include <vector>

// zotero.txt next to EBOOT.PBP, one "name = value" per line, # comments:
//   key = <API key from zotero.org/settings/keys>
//   user = <numeric userID shown on that page>
//   wifi = 1          (which saved network connection to use, 1-based)
//   selftest = 1      (log the library to zotero_selftest.txt at startup;
//                      2 also downloads the smallest EPUB)
struct ZoteroConfig {
  std::string apiKey;
  std::string userId;
  int wifiProfile = 1;
  int selfTest = 0;
  bool Valid() const { return !apiKey.empty() && !userId.empty(); }
};

// A file attached to a Zotero item: what PSPReader downloads.
struct ZoteroAttachment {
  std::string key;
  std::string parentKey;
  std::string title;    // "EPUB", "Full Text" ...
  std::string filename; // stored file name
  std::string contentType;
  std::string md5;      // of the stored file; empty if none uploaded
  long long size = -1;  // bytes, -1 if unknown
  int version = 0;
  bool IsEpub() const;
};

// A regular (top-level) Zotero item: the book an attachment belongs to.
struct ZoteroItem {
  std::string key;
  std::string itemType;
  std::string title;
  std::string creators; // "Gray", "Levine and Milgrom", "Ashley et al."
  std::string date;
  std::vector<std::string> collections;
  int version = 0;
};

struct ZoteroCollection {
  std::string key;
  std::string name;
  std::string parentKey; // empty at the top level
  int numItems = 0;
};

struct JsonValue;

namespace ZoteroApi {

extern const char *const kBaseUrl; // https://api.zotero.org

bool ParseConfig(const std::string &text, ZoteroConfig &out);

// URLs for one page of results. start is the offset, limit at most 100.
std::string AttachmentsUrl(const ZoteroConfig &c, int start, int limit);
std::string TopItemsUrl(const ZoteroConfig &c, int start, int limit);
std::string CollectionsUrl(const ZoteroConfig &c, int start, int limit);
std::string FileUrl(const ZoteroConfig &c, const std::string &itemKey);
// The text Zotero indexed from an attachment (JSON with "content" and
// "totalChars"); 404 when it has none.
std::string FulltextUrl(const ZoteroConfig &c, const std::string &itemKey);
// The request headers every call sends (API version and key).
std::vector<std::string> Headers(const ZoteroConfig &c);

// Response bodies (a JSON array of items). False if not valid JSON.
bool ParseAttachments(const std::string &json,
                      std::vector<ZoteroAttachment> &out);
bool ParseItems(const std::string &json, std::vector<ZoteroItem> &out);
bool ParseCollections(const std::string &json,
                      std::vector<ZoteroCollection> &out);

// Drops attachments that are not in My Library: the API leaves out
// trashed items, but not the attachments of a trashed parent. An
// attachment stays if it is standalone or its parent is in `items` (all
// top-level items, which the API already lists without the trash).
void KeepInLibrary(const std::vector<ZoteroItem> &items,
                   std::vector<ZoteroAttachment> &attachments);

// Value of a response header, case-insensitive, from the raw header block.
// "Total-Results" and "Last-Modified-Version" drive paging and caching.
std::string Header(const std::string &rawHeaders, const char *name);
int HeaderInt(const std::string &rawHeaders, const char *name, int def);

// "Gray", "Levine and Milgrom" or "Ashley et al." from a creators array.
std::string CreatorSummary(const JsonValue *creators);

} // namespace ZoteroApi
