#pragma once

// Talks to the Zotero Web API over Wi-Fi: lists the library a page at a
// time and downloads one attachment on request.

#include "zotero_api.h"
#include <string>
#include <vector>

struct ZoteroLibrary {
  std::vector<ZoteroCollection> collections;
  std::vector<ZoteroItem> items;             // top-level items
  std::vector<ZoteroAttachment> epubs;       // EPUB attachments only
  int version = 0;                           // Last-Modified-Version
  const ZoteroItem *Parent(const ZoteroAttachment &a) const;
};

namespace ZoteroClient {

// Reads the plugin's settings (plugins/zotero/settings.txt). False when
// missing or incomplete.
bool LoadConfig(ZoteroConfig &out, const char *path);

// Fetches collections, top-level items and EPUB attachments, 100 per
// request. Needs Wi-Fi (Net::Connect) first.
bool FetchLibrary(const ZoteroConfig &c, ZoteroLibrary &out,
                  std::string &err);

// Downloads an attachment's file to `path`, checked against its MD5.
bool DownloadFile(const ZoteroConfig &c, const ZoteroAttachment &a,
                  const std::string &path,
                  bool (*progress)(void *, long long, long long), void *ctx,
                  std::string &err);

// The startup self-test (settings "selftest = 1" or "2"): connects,
// fetches the library and writes selftest.txt in the plugin folder `dir`.
// Blocks until done.
void RunSelfTest(const std::string &dir);

} // namespace ZoteroClient
