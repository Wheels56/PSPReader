#include "zotero_client.h"
#include "debug_logger.h"
#include "net.h"

#include <pspkernel.h>
#include <psprtc.h>

#include <cstdio>
#include <map>

const ZoteroItem *ZoteroLibrary::Parent(const ZoteroAttachment &a) const {
  for (const ZoteroItem &i : items)
    if (i.key == a.parentKey)
      return &i;
  return nullptr;
}

bool ZoteroClient::LoadConfig(ZoteroConfig &out, const char *path) {
  out = ZoteroConfig();
  FILE *f = fopen(path, "rb");
  if (!f)
    return false;
  std::string text;
  char buf[512];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < 8192)
    text.append(buf, n);
  fclose(f);
  return ZoteroApi::ParseConfig(text, out);
}

namespace {

std::string Describe(const Http::Response &r) {
  char b[64];
  if (!r.error.empty())
    return r.error;
  if (r.status == 403)
    return "Zotero refused the API key (403): check key and user in "
           "plugins/zotero/settings.txt";
  snprintf(b, sizeof b, "HTTP %ld", r.status);
  return b;
}

// Pages through one listing; `parse` appends a page's entries.
template <class T, class Parse>
bool FetchAll(const ZoteroConfig &c, std::string (*url)(const ZoteroConfig &,
                                                        int, int),
              Parse parse, std::vector<T> &out, int &version,
              std::string &err) {
  out.clear();
  const int kPage = 100;
  for (int start = 0;; start += kPage) {
    Http::Response r;
    if (!Http::Get(url(c, start, kPage), ZoteroApi::Headers(c), r)) {
      err = Describe(r);
      return false;
    }
    std::vector<T> page;
    if (!parse(r.body, page)) {
      err = "Zotero sent data PSPReader could not read";
      return false;
    }
    out.insert(out.end(), page.begin(), page.end());
    int v = ZoteroApi::HeaderInt(r.headers, "Last-Modified-Version", 0);
    if (v > version)
      version = v;
    int total = ZoteroApi::HeaderInt(r.headers, "Total-Results", -1);
    if (page.empty() || total < 0 || start + kPage >= total)
      return true;
  }
}

} // namespace

bool ZoteroClient::FetchLibrary(const ZoteroConfig &c, ZoteroLibrary &out,
                                std::string &err) {
  out = ZoteroLibrary();
  if (!FetchAll(c, ZoteroApi::CollectionsUrl, ZoteroApi::ParseCollections,
                out.collections, out.version, err))
    return false;
  if (!FetchAll(c, ZoteroApi::TopItemsUrl, ZoteroApi::ParseItems, out.items,
                out.version, err))
    return false;
  std::vector<ZoteroAttachment> all;
  if (!FetchAll(c, ZoteroApi::AttachmentsUrl, ZoteroApi::ParseAttachments,
                all, out.version, err))
    return false;
  ZoteroApi::KeepInLibrary(out.items, all); // not the trash
  for (const ZoteroAttachment &a : all)
    if (a.IsEpub())
      out.epubs.push_back(a);
  return true;
}

bool ZoteroClient::DownloadFile(const ZoteroConfig &c,
                                const ZoteroAttachment &a,
                                const std::string &path,
                                bool (*progress)(void *, long long, long long),
                                void *ctx, std::string &err) {
  Http::Response r;
  if (!Http::Download(ZoteroApi::FileUrl(c, a.key), ZoteroApi::Headers(c),
                      path, a.md5, progress, ctx, r)) {
    err = r.status == 404 ? "this file is not in Zotero storage (404)"
                          : Describe(r);
    return false;
  }
  return true;
}

namespace {

unsigned NowMs() {
  u64 t = 0;
  sceRtcGetCurrentTick(&t);
  return (unsigned)(t / 1000);
}

bool LogProgress(void *ctx, long long done, long long total) {
  long long *last = (long long *)ctx;
  if (done - *last >= 1024 * 1024 || (total > 0 && done == total)) {
    DebugLogger::Log("Zotero: downloaded %lld / %lld bytes", done, total);
    *last = done;
  }
  return true;
}

} // namespace

void ZoteroClient::RunSelfTest(const std::string &dir) {
  ZoteroConfig c;
  bool valid = LoadConfig(c, (dir + "/settings.txt").c_str());
  if (c.selfTest == 0)
    return;
  FILE *out = fopen((dir + "/selftest.txt").c_str(), "w");
  if (!out)
    return;
  fprintf(out, "PSPReader Zotero self-test\n\n");
  std::string err;
  unsigned t0 = NowMs();
  if (!Net::Connect(c.wifiProfile, 30000, err, Net::kClientZotero)) {
    fprintf(out, "Wi-Fi: FAILED: %s\n", err.c_str());
    fclose(out);
    return;
  }
  fprintf(out, "Wi-Fi: connected to network #%d in %u ms\n", c.wifiProfile,
          NowMs() - t0);

  // 1. HTTPS without a key: proves TLS and certificate checking.
  t0 = NowMs();
  Http::Response r;
  Http::SetTrace(true);
  bool ok = Http::Get(std::string(ZoteroApi::kBaseUrl) + "/itemTypes",
                      ZoteroApi::Headers(ZoteroConfig()), r);
  fprintf(out, "HTTPS api.zotero.org/itemTypes: %s, HTTP %ld, %u bytes, "
               "%u ms\n",
          ok ? "OK" : ("FAILED: " + Describe(r)).c_str(), r.status,
          (unsigned)r.body.size(), NowMs() - t0);
  Http::SetTrace(false);
  if (!ok) {
    std::string probe;
    Net::ProbeSocket("api.zotero.org", probe);
    fprintf(out, "--- socket probe ---\n%s", probe.c_str());
  }
  if (!ok)
    fprintf(out, "--- curl trace ---\n%s--- end trace ---\n", r.trace.c_str());

  // 2. The library itself.
  if (!valid) {
    fprintf(out, "\nsettings.txt has no valid key/user: library skipped.\n");
  } else {
    ZoteroLibrary lib;
    t0 = NowMs();
    if (!FetchLibrary(c, lib, err)) {
      fprintf(out, "Library: FAILED: %s\n", err.c_str());
    } else {
      fprintf(out,
              "Library: version %d, %u collections, %u items, %u EPUBs, "
              "%u ms\n\n",
              lib.version, (unsigned)lib.collections.size(),
              (unsigned)lib.items.size(), (unsigned)lib.epubs.size(),
              NowMs() - t0);
      std::map<std::string, std::string> colName;
      for (const ZoteroCollection &col : lib.collections) {
        colName[col.key] = col.name;
        fprintf(out, "Collection: %s (%d items)\n", col.name.c_str(),
                col.numItems);
      }
      fprintf(out, "\n");
      const ZoteroAttachment *smallest = nullptr;
      for (const ZoteroAttachment &a : lib.epubs) {
        const ZoteroItem *p = lib.Parent(a);
        fprintf(out, "EPUB %s: %s\n", a.key.c_str(),
                p ? p->title.c_str() : a.filename.c_str());
        if (p) {
          fprintf(out, "    %s, %s\n", p->creators.c_str(), p->date.c_str());
          for (const std::string &k : p->collections)
            fprintf(out, "    in: %s\n", colName[k].c_str());
        }
        fprintf(out, "    file: %s, %lld bytes, md5 %s\n", a.filename.c_str(),
                a.size, a.md5.empty() ? "(not uploaded)" : a.md5.c_str());
        if (!a.md5.empty() && a.size > 0 &&
            (!smallest || a.size < smallest->size))
          smallest = &a;
      }
      // 3. Optional: one real download, checked against Zotero's MD5.
      if (c.selfTest >= 2 && smallest) {
        std::string path = "books/zotero-" + smallest->key + ".epub";
        long long last = 0;
        t0 = NowMs();
        bool dl = DownloadFile(c, *smallest, path, LogProgress, &last, err);
        unsigned ms = NowMs() - t0;
        fprintf(out, "\nDownload %s (%lld bytes) -> %s: %s, %u ms (%.1f KB/s)\n",
                smallest->key.c_str(), smallest->size, path.c_str(),
                dl ? "OK, MD5 verified" : ("FAILED: " + err).c_str(), ms,
                ms ? smallest->size / 1.024 / ms : 0.0);
      }
    }
  }
  fclose(out);
  Net::Disconnect(Net::kClientZotero);
  DebugLogger::Log("Zotero self-test finished");
}
