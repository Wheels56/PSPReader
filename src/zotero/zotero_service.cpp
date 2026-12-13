#include "zotero_service.h"
#include "debug_logger.h"
#include "net.h"
#include "zotero_client.h"

#include <SDL2/SDL.h>
#include <pspiofilemgr.h>
#include <psppower.h>
#include <pspwlan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

using namespace ZoteroService;

namespace {

SDL_mutex *g_mu = nullptr;
SDL_cond *g_cv = nullptr;
SDL_Thread *g_thread = nullptr;

// All below are guarded by g_mu.
bool g_quit = false;
volatile bool g_workerDone = false; // set as the worker returns
bool g_refreshWanted = false;
bool g_screenOpen = false;
bool g_cancelCurrent = false;
bool g_syncWanted = false; // send / fetch reading positions
SyncState g_sync;
uint32_t g_lastListed = 0; // SDL ticks
ZoteroConfig g_cfg;
std::string g_dir = "."; // the plugin folder: settings, cache, positions
ZoteroShelf g_shelf;
Status g_st;

struct Lock {
  Lock() { SDL_LockMutex(g_mu); }
  ~Lock() { SDL_UnlockMutex(g_mu); }
};

std::string CachePath() {
  return g_dir + "/zotero_" + g_cfg.userId + ".cache";
}
std::string PositionsPath() {
  return g_dir + "/zotero_" + g_cfg.userId + ".positions";
}

void WriteText(const std::string &text, const std::string &path);

// Call with g_mu held.
void SavePositions() { WriteText(PositionSync::Serialize(g_sync), PositionsPath()); }

void SetMessage(const std::string &m, bool error) {
  g_st.message = m;
  g_st.messageIsError = error;
  g_st.messageSerial++;
}

std::string ReadFile(const std::string &path, size_t max) {
  std::string text;
  FILE *f = fopen(path.c_str(), "rb");
  if (!f)
    return text;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < max)
    text.append(buf, n);
  fclose(f);
  return text;
}

void WriteCache(const ZoteroShelf &s, const std::string &path) {
  WriteText(Shelf::Serialize(s), path);
}

void WriteText(const std::string &text, const std::string &path) {
  std::string tmp = path + ".tmp";
  FILE *f = fopen(tmp.c_str(), "wb");
  if (!f)
    return;
  bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
  ok = fclose(f) == 0 && ok;
  remove(path.c_str());
  if (!ok || rename(tmp.c_str(), path.c_str()) != 0)
    remove(tmp.c_str());
}

// Free bytes on the device PSPReader runs from (ms0: or ef0:), -1 if
// unknown.
long long FreeSpace() {
  char cwd[256] = {0};
  if (!getcwd(cwd, sizeof cwd))
    return -1;
  char *colon = strchr(cwd, ':');
  if (!colon)
    return -1;
  colon[1] = 0;
  struct {
    unsigned maxClusters, freeClusters, maxSectors, sectorSize,
        sectorCount;
  } info = {};
  void *p = &info;
  if (sceIoDevctl(cwd, 0x02425818, &p, sizeof p, nullptr, 0) < 0)
    return -1;
  return (long long)info.freeClusters * info.sectorSize * info.sectorCount;
}

bool EnsureOnline(std::string &err) {
  if (Net::IsConnected()) // another plugin's Wi-Fi: hold it too
    return Net::Connect(g_cfg.wifiProfile, 20000, err, Net::kClientZotero);
  if (sceWlanGetSwitchState() == 0) {
    err = "Turn on the Wi-Fi switch to reach Zotero";
    return false;
  }
  int profile;
  {
    Lock l;
    g_st.phase = CONNECTING;
    profile = g_cfg.wifiProfile;
  }
  if (!Net::Connect(profile, 20000, err, Net::kClientZotero)) {
    err = "Wi-Fi: " + err;
    return false;
  }
  Lock l;
  g_st.online = true;
  return true;
}

bool OnProgress(void *, long long done, long long total) {
  static uint32_t lastTick = 0;
  uint32_t now = SDL_GetTicks();
  if (now - lastTick > 5000) {
    scePowerTick(PSP_POWER_TICK_SUSPEND); // no auto sleep mid-download
    lastTick = now;
  }
  Lock l;
  g_st.done = done;
  if (total > 0)
    g_st.total = total;
  return !g_cancelCurrent && !g_quit;
}

void DoRefresh() {
  std::string err;
  if (!EnsureOnline(err)) {
    Lock l;
    SetMessage(err, true);
    return;
  }
  ZoteroConfig cfg;
  {
    Lock l;
    g_st.phase = LISTING;
    cfg = g_cfg;
  }
  ZoteroLibrary lib;
  if (!ZoteroClient::FetchLibrary(cfg, lib, err)) {
    DebugLogger::Log("Zotero: listing failed: %s", err.c_str());
    Lock l;
    SetMessage("Could not list your Zotero library: " + err, true);
    return;
  }
  ZoteroShelf s = Shelf::Build(lib.collections, lib.items, lib.epubs,
                               lib.version);
  {
    Lock l;
    Shelf::CarryFormats(g_shelf, s); // already checked, unchanged
  }
  WriteCache(s, CachePath());
  DebugLogger::Log("Zotero: listed %d EPUBs (library version %d)",
                   (int)s.books.size(), s.version);
  Lock l;
  g_shelf = s;
  g_st.shelfSerial++;
  g_st.listed = true;
  g_lastListed = SDL_GetTicks();
  if (g_st.messageIsError)
    SetMessage("", false);
}

// Reading positions: what the key may do, then send PSPReader's places
// (when allowed) and fetch Zotero's. Needs Wi-Fi.
void SyncPositions() {
  ZoteroConfig cfg;
  bool accessKnown, couldWrite;
  {
    Lock l;
    cfg = g_cfg;
    accessKnown = g_sync.accessKnown;
    couldWrite = g_sync.canWrite;
  }
  std::vector<std::string> headers = ZoteroApi::Headers(cfg);
  Http::Response r;
  if (!accessKnown || !couldWrite) { // a read-only key may since allow it
    bool canWrite = false;
    if (Http::Get(PositionSync::KeyUrl(), headers, r, 64 * 1024) &&
        PositionSync::ParseKeyAccess(r.body, canWrite)) {
      Lock l;
      g_sync.accessKnown = true;
      g_sync.canWrite = canWrite;
      g_st.canWrite = canWrite;
      DebugLogger::Log("Zotero: key %s write", canWrite ? "can" : "cannot");
    }
  }
  auto pull = [&]() {
    Http::Response g;
    std::map<std::string, std::pair<std::string, int>> remote;
    if (!Http::Get(PositionSync::SettingsUrl(cfg), headers, g) ||
        !PositionSync::ParseSettings(g.body, remote)) {
      DebugLogger::Log("Zotero: positions not fetched (%s)",
                       g.error.empty() ? "bad reply" : g.error.c_str());
      return false;
    }
    Lock l;
    PositionSync::Merge(g_sync, remote);
    return true;
  };
  pull();
  // Send places read here. A 412 means the setting changed meanwhile:
  // fetch it and send again, as the place just read here is the latest.
  std::vector<std::pair<std::string, std::string>> todo;
  {
    Lock l;
    if (g_sync.canWrite)
      for (const auto &b : g_sync.books)
        if (!b.second.pending.empty())
          todo.push_back(std::make_pair(b.first, b.second.pending));
  }
  for (const auto &t : todo) {
    for (int attempt = 0; attempt < 2; attempt++) {
      int version;
      {
        Lock l;
        version = g_sync.books[t.first].remoteVersion;
      }
      Http::Response w;
      bool ok = Http::Send("PUT", PositionSync::SettingUrl(cfg, t.first),
                           headers, PositionSync::SettingBody(t.second, version),
                           w);
      if (ok) {
        int v = ZoteroApi::HeaderInt(w.headers, "Last-Modified-Version", 0);
        DebugLogger::Log("Zotero: sent position of %s (version %d)",
                         t.first.c_str(), v);
        Lock l;
        PositionSync::Sent(g_sync, t.first, t.second, v);
        g_st.positionsSent++;
        break;
      }
      DebugLogger::Log("Zotero: sending position of %s: HTTP %ld %s",
                       t.first.c_str(), w.status, w.error.c_str());
      if (w.status != 412 || !pull())
        break;
    }
  }
  Lock l;
  SavePositions();
}

// Finds which books are only page images (scans), from the text Zotero
// indexed. Reads at most a few KB per book: a longer reply already shows
// there is text. Only books that are new or changed are checked.
void CheckFormats() {
  ZoteroConfig cfg;
  std::vector<ZoteroBook> todo;
  {
    Lock l;
    cfg = g_cfg;
    for (const ZoteroBook &b : g_shelf.books)
      if (b.Uploaded() && b.formatVersion != b.version)
        todo.push_back(b);
  }
  bool changed = false;
  for (const ZoteroBook &b : todo) {
    {
      Lock l;
      if (g_quit || !g_st.queue.empty() || g_refreshWanted)
        break; // downloads come first; the rest is checked next time
    }
    Http::Response r;
    bool ok = Http::Get(ZoteroApi::FulltextUrl(cfg, b.key),
                        ZoteroApi::Headers(cfg), r,
                        Shelf::FulltextLimit(b.size));
    EpubFormat f = FORMAT_UNKNOWN;
    if (!ok && r.tooLarge)
      f = FORMAT_TEXT;
    else if (ok && r.status == 200)
      f = Shelf::ClassifyFulltext(r.body, b.size);
    else if (r.status != 404) // 404: Zotero has not indexed it (yet)
      DebugLogger::Log("Zotero: text check of %s failed: %s", b.key.c_str(),
                       r.error.empty() ? "HTTP error" : r.error.c_str());
    if (f == FORMAT_UNKNOWN)
      continue; // try again next time
    DebugLogger::Log("Zotero: %s is %s", b.key.c_str(),
                     f == FORMAT_IMAGES ? "page images" : "text");
    Lock l;
    for (ZoteroBook &s : g_shelf.books)
      if (s.key == b.key && s.version == b.version) {
        s.format = f;
        s.formatVersion = b.version;
        changed = true;
      }
    g_st.shelfSerial++;
  }
  if (changed) {
    ZoteroShelf copy;
    {
      Lock l;
      copy = g_shelf;
    }
    WriteCache(copy, CachePath());
  }
}

void DoDownload(const std::string &key) {
  ZoteroBook book;
  ZoteroConfig cfg;
  bool found = false;
  {
    Lock l;
    cfg = g_cfg;
    for (const ZoteroBook &b : g_shelf.books)
      if (b.key == key) {
        book = b;
        found = true;
      }
  }
  std::string err;
  if (!found)
    err = "This book is no longer in your Zotero library";
  else if (!book.Uploaded())
    err = "Not uploaded to Zotero storage yet";
  else if (book.ImagesOnly())
    err = "Incompatible EPUB Format";
  if (err.empty() && book.size > 0) {
    long long free = FreeSpace();
    if (free >= 0 && free < book.size + 1024 * 1024)
      err = "Not enough space on the Memory Stick (" +
            Shelf::FormatSize(book.size) + " needed)";
  }
  if (err.empty())
    EnsureOnline(err);
  if (err.empty()) {
    {
      Lock l;
      g_st.phase = DOWNLOADING;
    }
    mkdir("books", 0777);
    ZoteroAttachment a;
    a.key = book.key;
    a.md5 = book.md5;
    a.size = book.size;
    DebugLogger::Log("Zotero: downloading %s (%lld bytes)", key.c_str(),
                     book.size);
    bool ok = ZoteroClient::DownloadFile(cfg, a, Shelf::LocalPath(key),
                                         OnProgress, nullptr, err);
    Lock l;
    if (ok) {
      g_st.failed.erase(key);
      g_st.filesSerial++;
      SetMessage("Downloaded " + book.title, false);
      return;
    }
    if (g_cancelCurrent || g_quit) {
      g_st.failed.erase(key);
      return;
    }
  }
  DebugLogger::Log("Zotero: download of %s failed: %s", key.c_str(),
                   err.c_str());
  Lock l;
  g_st.failed[key] = err;
  SetMessage(err, true);
}

int Worker(void *) {
  SDL_LockMutex(g_mu);
  while (!g_quit) {
    if (g_syncWanted && !g_refreshWanted) {
      g_syncWanted = false;
      SDL_UnlockMutex(g_mu);
      std::string err;
      if (EnsureOnline(err)) {
        {
          Lock l;
          g_st.phase = LISTING;
        }
        SyncPositions();
      } else {
        DebugLogger::Log("Zotero: no sync: %s", err.c_str());
      }
      SDL_LockMutex(g_mu);
      continue;
    }
    if (!g_refreshWanted && g_st.queue.empty()) {
      g_st.phase = IDLE;
      if (!g_screenOpen && g_st.online) {
        g_st.online = false;
        SDL_UnlockMutex(g_mu);
        Net::Disconnect(Net::kClientZotero); // save battery once nothing needs Wi-Fi
        DebugLogger::Log("Zotero: Wi-Fi off");
        SDL_LockMutex(g_mu);
        continue;
      }
      SDL_CondWaitTimeout(g_cv, g_mu, 2000);
      continue;
    }
    if (g_refreshWanted) {
      g_refreshWanted = false;
      SDL_UnlockMutex(g_mu);
      DoRefresh();
      g_syncWanted = false;
      if (Net::IsConnected())
        SyncPositions();
      CheckFormats();
      SDL_LockMutex(g_mu);
      continue;
    }
    std::string key = g_st.queue.front();
    g_st.queue.erase(g_st.queue.begin());
    g_st.current = key;
    g_st.done = 0;
    g_st.total = -1;
    g_cancelCurrent = false;
    SDL_UnlockMutex(g_mu);
    DoDownload(key);
    SDL_LockMutex(g_mu);
    g_st.current.clear();
  }
  SDL_UnlockMutex(g_mu);
  g_workerDone = true;
  return 0;
}

} // namespace

void ZoteroService::Start(const std::string &dir) {
  if (g_thread)
    return;
  g_dir = dir;
  ZoteroConfig cfg;
  bool configured =
      ZoteroClient::LoadConfig(cfg, (dir + "/settings.txt").c_str()) &&
      cfg.Valid();
  g_mu = SDL_CreateMutex();
  g_cv = SDL_CreateCond();
  Lock l;
  g_cfg = cfg;
  g_st.configured = configured;
  if (!configured)
    return; // nothing to do without a key
  if (Shelf::Parse(ReadFile(CachePath(), 4 * 1024 * 1024), g_shelf))
    g_st.shelfSerial++;
  PositionSync::Parse(ReadFile(PositionsPath(), 1024 * 1024), g_sync);
  g_st.canWrite = g_sync.canWrite;
  // curl and mbedTLS need a roomy stack for the TLS handshake.
  g_thread = SDL_CreateThreadWithStackSize(Worker, "zotero", 256 * 1024,
                                           nullptr);
  if (!g_thread) {
    // Keep Zotero on the library screen, with the reason, rather than
    // hiding it.
    DebugLogger::Log("Zotero: no worker thread: %s", SDL_GetError());
    g_st.message = "Not enough memory to start Zotero";
    g_st.messageIsError = true;
    g_st.messageSerial++;
  }
}

bool ZoteroService::Stop(int timeoutMs) {
  if (!g_thread)
    return true;
  {
    Lock l;
    g_quit = true;
    g_cancelCurrent = true;
    SDL_CondSignal(g_cv);
  }
  // A transfer notices the cancel within a second or so, but a TLS
  // handshake step can keep the CPU for several seconds without checking:
  // wait a while, and leave a worker that is still busy to the system's
  // exit rather than hang the PSP.
  for (int waited = 0; !g_workerDone && waited < timeoutMs; waited += 20)
    SDL_Delay(20);
  if (!g_workerDone) {
    DebugLogger::Log("Zotero: worker still busy at exit");
    return false;
  }
  SDL_WaitThread(g_thread, nullptr);
  g_thread = nullptr;
  return true;
}

Status ZoteroService::GetStatus() {
  if (!g_mu)
    return Status();
  Lock l;
  return g_st;
}

ZoteroShelf ZoteroService::GetShelf() {
  if (!g_mu)
    return ZoteroShelf();
  Lock l;
  return g_shelf;
}

void ZoteroService::SetScreenOpen(bool open) {
  if (!g_thread)
    return;
  Lock l;
  g_screenOpen = open;
  if (open && g_st.configured &&
      (!g_st.listed || SDL_GetTicks() - g_lastListed > 10 * 60 * 1000))
    g_refreshWanted = true;
  SDL_CondSignal(g_cv);
}

void ZoteroService::Refresh() {
  if (!g_thread)
    return;
  Lock l;
  g_refreshWanted = true;
  SDL_CondSignal(g_cv);
}

void ZoteroService::Download(const std::string &key) {
  if (!g_thread)
    return;
  Lock l;
  if (g_st.Pending(key))
    return;
  g_st.failed.erase(key);
  g_st.queue.push_back(key);
  SDL_CondSignal(g_cv);
}

void ZoteroService::Cancel(const std::string &key) {
  if (!g_thread)
    return;
  Lock l;
  auto it = std::find(g_st.queue.begin(), g_st.queue.end(), key);
  if (it != g_st.queue.end())
    g_st.queue.erase(it);
  if (g_st.current == key)
    g_cancelCurrent = true;
}

bool ZoteroService::Remove(const std::string &key) {
  remove(Shelf::LocalPath(key).c_str());
  if (IsDownloaded(key))
    return false; // still there (in use?)
  if (g_mu) {
    Lock l;
    g_st.filesSerial++;
  }
  return true;
}

std::string ZoteroService::TakeZoteroPosition(const std::string &key) {
  if (!g_thread)
    return "";
  Lock l;
  std::string cfi = PositionSync::TakeNewer(g_sync, key);
  if (!cfi.empty())
    SavePositions();
  return cfi;
}

void ZoteroService::SavePosition(const std::string &key,
                                 const std::string &cfi) {
  if (!g_thread)
    return;
  Lock l;
  if (!PositionSync::SetPending(g_sync, key, cfi))
    return;
  SavePositions();
  if (g_sync.canWrite || !g_sync.accessKnown) {
    g_syncWanted = true;
    SDL_CondSignal(g_cv);
  }
}

bool ZoteroService::FinishSync(int timeoutMs) {
  if (!g_thread)
    return true;
  for (int waited = 0; waited < timeoutMs; waited += 50) {
    {
      Lock l;
      if (!g_syncWanted && !g_refreshWanted && g_st.phase == IDLE)
        return true;
    }
    SDL_Delay(50);
  }
  DebugLogger::Log("Zotero: sync not finished at exit");
  return false;
}

bool ZoteroService::IsDownloaded(const std::string &key) {
  struct stat st;
  return stat(Shelf::LocalPath(key).c_str(), &st) == 0 && st.st_size > 0;
}
