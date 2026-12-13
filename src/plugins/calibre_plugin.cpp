// The Calibre plugin: the EPUBs in a calibre library, from calibre's
// content server over Wi-Fi, with reading positions shared with
// calibre's browser viewer. Like Zotero, a background thread does the
// network work; the screen is the shared library screen.
//
// Files in plugins/calibre/: settings.txt (calibre_api.h), library.cache
// (the list, to show it offline) and positions.txt (which of calibre's
// positions have been seen already).

#include "calibre_api.h"
#include "debug_logger.h"
#include "net.h"
#include "plugin.h"
#include "plugin_registry.h"

#include <SDL2/SDL.h>
#include <psppower.h>
#include <pspwlan.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <sys/stat.h>

namespace {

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

class CalibrePlugin : public RemoteLibraryPlugin {
public:
  const char *Id() const override { return "calibre"; }
  const char *Name() const override { return "Calibre"; }
  const char *Description() const override {
    return "EPUBs from your calibre library, with your place kept in sync";
  }

  bool WantsNetwork(const std::string &dir) override {
    CalibreConfig c;
    return CalibreApi::ParseConfig(
        ReadFile(dir + "/settings.txt", 8192), c);
  }

  void Start(const std::string &d) override {
    dir = d;
    mu = SDL_CreateMutex();
    cv = SDL_CreateCond();
    Lock l(mu);
    st.configured =
        CalibreApi::ParseConfig(ReadFile(dir + "/settings.txt", 8192), cfg);
    st.canWrite = true;
    if (!st.configured)
      return;
    if (Shelf::Parse(ReadFile(dir + "/library.cache", 4 * 1024 * 1024),
                     shelf))
      st.shelfSerial++;
    LoadSeen();
    thread = SDL_CreateThreadWithStackSize(WorkerMain, "calibre",
                                           256 * 1024, this);
    if (!thread) {
      DebugLogger::Log("Calibre: no worker thread: %s", SDL_GetError());
      SetMessage("Not enough memory to start Calibre", true);
    }
  }

  bool Stop(int timeoutMs) override {
    if (!thread)
      return true;
    {
      Lock l(mu);
      quit = true;
      cancelCurrent = true;
      SDL_CondSignal(cv);
    }
    for (int waited = 0; !workerDone && waited < timeoutMs; waited += 50)
      SDL_Delay(50);
    if (!workerDone)
      return false;
    SDL_WaitThread(thread, nullptr);
    thread = nullptr;
    return true;
  }

  // ---- RemoteLibrary ----------------------------------------------------
  const char *SetupHint() const override {
    return "Put your server's address in plugins/calibre/settings.txt";
  }
  const char *EmptyHint() const override {
    return "Add EPUB books to calibre, then press Triangle";
  }
  RemoteLib::Status GetStatus() override {
    if (!mu)
      return RemoteLib::Status();
    Lock l(mu);
    return st;
  }
  ZoteroShelf GetShelf() override {
    if (!mu)
      return ZoteroShelf();
    Lock l(mu);
    return shelf;
  }
  void SetScreenOpen(bool open) override {
    if (!mu)
      return;
    Lock l(mu);
    screenOpen = open;
    // Listing again when it has not been in the last 10 minutes.
    if (open && st.configured &&
        (!st.listed || SDL_GetTicks() - lastListed > 10 * 60 * 1000))
      refreshWanted = true;
    SDL_CondSignal(cv);
  }
  void Refresh() override {
    if (!mu)
      return;
    Lock l(mu);
    refreshWanted = true;
    SDL_CondSignal(cv);
  }
  void Download(const std::string &key) override {
    if (!mu)
      return;
    Lock l(mu);
    if (st.Pending(key))
      return;
    st.queue.push_back(key);
    st.failed.erase(key);
    SDL_CondSignal(cv);
  }
  void Cancel(const std::string &key) override {
    if (!mu)
      return;
    Lock l(mu);
    for (size_t i = 0; i < st.queue.size(); i++)
      if (st.queue[i] == key)
        st.queue.erase(st.queue.begin() + i--);
    if (st.current == key)
      cancelCurrent = true;
  }
  bool Remove(const std::string &key) override {
    remove(LocalPath(key).c_str());
    if (IsDownloaded(key))
      return false;
    if (mu) {
      Lock l(mu);
      st.filesSerial++;
    }
    return true;
  }
  bool IsDownloaded(const std::string &key) override {
    struct stat s;
    return stat(LocalPath(key).c_str(), &s) == 0 && s.st_size > 0;
  }
  std::string LocalPath(const std::string &key) override {
    return CalibreApi::LocalPath(atoi(key.c_str()));
  }

  // ---- Reading positions -----------------------------------------------
  bool OwnsBook(const std::string &path) override {
    return CalibreApi::IdFromPath(path) > 0;
  }

  BookPlace TakePlace(const std::string &path) override {
    BookPlace place;
    int id = CalibreApi::IdFromPath(path);
    if (!mu || id <= 0)
      return place;
    Lock l(mu);
    auto it = remote.find(id);
    if (it == remote.end() || it->second.epoch <= seen[id])
      return place;
    // Read further on another device since: go there, once.
    place.cfi = CalibreApi::ToPspCfi(it->second.cfi);
    place.fraction = it->second.fraction;
    seen[id] = it->second.epoch;
    SaveSeen();
    DebugLogger::Log("Calibre: book %d: place from %s", id,
                     it->second.device.c_str());
    return place;
  }

  void SavePlace(const std::string &path, const BookPlace &place) override {
    int id = CalibreApi::IdFromPath(path);
    if (!mu || id <= 0 || !thread)
      return;
    Lock l(mu);
    toSend[id] = place;
    sendWanted = true;
    SDL_CondSignal(cv);
  }

  bool HasPlacesToSend() override {
    if (!mu)
      return false;
    Lock l(mu);
    return !toSend.empty() || sending;
  }

  void FinishSending(int timeoutMs) override {
    for (int waited = 0; waited < timeoutMs && HasPlacesToSend();
         waited += 50)
      SDL_Delay(50);
  }

private:
  struct Lock {
    SDL_mutex *m;
    explicit Lock(SDL_mutex *m) : m(m) { SDL_LockMutex(m); }
    ~Lock() { SDL_UnlockMutex(m); }
  };

  // Called with mu held.
  void SetMessage(const std::string &m, bool error) {
    st.message = m;
    st.messageIsError = error;
    st.messageSerial++;
  }

  // Which calibre position each book was last moved to or sent past.
  void LoadSeen() {
    std::string text = ReadFile(dir + "/positions.txt", 256 * 1024);
    size_t pos = 0;
    while (pos < text.size()) {
      size_t nl = text.find('\n', pos);
      if (nl == std::string::npos)
        nl = text.size();
      std::string line = text.substr(pos, nl - pos);
      pos = nl + 1;
      size_t tab = line.find('\t');
      if (tab == std::string::npos)
        continue;
      int id = atoi(line.c_str());
      if (id > 0)
        seen[id] = atof(line.c_str() + tab + 1);
    }
  }
  void SaveSeen() {
    std::string text;
    char b[64];
    for (const auto &s : seen) {
      snprintf(b, sizeof b, "%d\t%.3f\n", s.first, s.second);
      text += b;
    }
    WriteText(text, dir + "/positions.txt");
  }

  std::string Describe(const Http::Response &r) {
    if (r.status == 401)
      return "Calibre refused the login: check username and password in "
             "plugins/calibre/settings.txt";
    if (r.status == 404)
      return "Not found on the Calibre server (404)";
    if (!r.error.empty())
      return "Cannot reach the Calibre server: " + r.error;
    return "Calibre server error (HTTP " + std::to_string(r.status) + ")";
  }

  bool EnsureOnline(std::string &err) {
    if (Net::IsConnected()) { // another plugin's Wi-Fi: hold it too
      bool ok = Net::Connect(cfg.wifiProfile, 20000, err,
                             Net::kClientCalibre);
      Lock l(mu);
      st.online = ok;
      return ok;
    }
    if (sceWlanGetSwitchState() == 0) {
      err = "Turn on the Wi-Fi switch to reach Calibre";
      return false;
    }
    {
      Lock l(mu);
      st.phase = RemoteLib::CONNECTING;
    }
    if (!Net::Connect(cfg.wifiProfile, 20000, err, Net::kClientCalibre)) {
      err = "Wi-Fi: " + err;
      return false;
    }
    Lock l(mu);
    st.online = true;
    return true;
  }

  // The library id on the server (library-info), once per session.
  bool EnsureLibrary(std::string &err) {
    if (!lib.empty())
      return true;
    Http::Response r;
    if (!Http::Get(CalibreApi::LibraryInfoUrl(cfg), CalibreApi::Headers(cfg),
                   r, 256 * 1024)) {
      err = Describe(r);
      return false;
    }
    return CalibreApi::PickLibrary(r.body, cfg.library, lib, err);
  }

  void DoRefresh() {
    std::string err;
    if (!EnsureOnline(err) || !EnsureLibrary(err)) {
      DebugLogger::Log("Calibre: refresh failed: %s", err.c_str());
      Lock l(mu);
      SetMessage(err, true);
      return;
    }
    {
      Lock l(mu);
      st.phase = RemoteLib::LISTING;
    }
    // Every EPUB's id, 200 at a time, then their details 50 at a time.
    std::vector<int> ids;
    int total = 0;
    const int kPage = 200, kMaxBooks = 5000;
    for (int offset = 0; offset < kMaxBooks; offset += kPage) {
      Http::Response r;
      if (!Http::Get(CalibreApi::SearchUrl(cfg, lib, offset, kPage),
                     CalibreApi::Headers(cfg), r, 512 * 1024) ||
          !CalibreApi::ParseSearch(r.body, ids, total)) {
        err = r.body.empty() || r.status != 200 ? Describe(r)
                                                : "Unexpected reply from Calibre";
        break;
      }
      if ((int)ids.size() >= total || quit)
        break;
    }
    std::vector<ZoteroBook> books;
    std::vector<ZoteroCollection> tags;
    for (size_t i = 0; err.empty() && i < ids.size() && !quit; i += 50) {
      std::vector<int> chunk(ids.begin() + i,
                             ids.begin() + std::min(ids.size(), i + 50));
      Http::Response r;
      if (!Http::Get(CalibreApi::BooksUrl(cfg, lib, chunk),
                     CalibreApi::Headers(cfg), r, 2 * 1024 * 1024) ||
          !CalibreApi::ParseBooks(r.body, chunk, books, tags))
        err = r.status != 200 ? Describe(r) : "Unexpected reply from Calibre";
    }
    if (quit)
      return; // a part of the list is not the list
    if (!err.empty()) {
      DebugLogger::Log("Calibre: listing failed: %s", err.c_str());
      Lock l(mu);
      SetMessage(err, true);
      return;
    }
    ZoteroShelf fresh = CalibreApi::MakeShelf(books, tags);
    WriteText(Shelf::Serialize(fresh), dir + "/library.cache");
    DebugLogger::Log("Calibre: %d EPUBs listed", (int)fresh.books.size());
    Lock l(mu);
    shelf = fresh;
    st.shelfSerial++;
    st.listed = true;
    lastListed = SDL_GetTicks();
  }

  // Calibre's positions for the books on the PSP.
  void FetchPositions() {
    std::vector<int> ids;
    {
      Lock l(mu);
      for (const ZoteroBook &b : shelf.books)
        if (IsDownloaded(b.key))
          ids.push_back(atoi(b.key.c_str()));
    }
    for (int id : ids) {
      if (quit)
        return;
      FetchPosition(id);
    }
  }

  void FetchPosition(int id) {
    Http::Response r;
    std::vector<CalibrePosition> all;
    if (!Http::Get(CalibreApi::GetPositionUrl(cfg, lib, id),
                   CalibreApi::Headers(cfg), r, 64 * 1024) ||
        !CalibreApi::ParsePositions(r.body, all))
      return;
    const CalibrePosition *p = CalibreApi::Newest(all, CalibreApi::kDevice);
    Lock l(mu);
    if (p)
      remote[id] = *p;
    else
      remote.erase(id);
  }

  void SendPlaces() {
    std::map<int, BookPlace> batch;
    {
      Lock l(mu);
      batch.swap(toSend);
      sending = !batch.empty();
    }
    if (batch.empty())
      return;
    std::string err;
    bool online = EnsureOnline(err) && EnsureLibrary(err);
    for (const auto &b : batch) {
      if (!online)
        break;
      std::string cfi = CalibreApi::FromPspCfi(b.second.cfi);
      Http::Response r;
      std::vector<std::string> h = CalibreApi::Headers(cfg);
      if (!Http::Send("POST", CalibreApi::SetPositionUrl(cfg, lib, b.first),
                      h, CalibreApi::PositionJson(cfi, b.second.fraction),
                      r)) {
        err = Describe(r);
        DebugLogger::Log("Calibre: position for %d not sent: %s", b.first,
                         err.c_str());
        continue;
      }
      // Everything calibre had until now is older than this place.
      std::vector<CalibrePosition> all;
      Http::Response g;
      double newest = 0;
      if (Http::Get(CalibreApi::GetPositionUrl(cfg, lib, b.first), h, g,
                    64 * 1024) &&
          CalibreApi::ParsePositions(g.body, all))
        newest = CalibreApi::NewestEpoch(all);
      DebugLogger::Log("Calibre: position for %d sent", b.first);
      Lock l(mu);
      if (newest > 0)
        seen[b.first] = std::max(seen[b.first], newest);
      remote.erase(b.first);
      SaveSeen();
      st.positionsSent++;
    }
    Lock l(mu);
    sending = false;
    if (!online)
      DebugLogger::Log("Calibre: positions not sent: %s", err.c_str());
  }

  static bool OnProgress(void *ctx, long long done, long long total) {
    CalibrePlugin *self = (CalibrePlugin *)ctx;
    static uint32_t lastTick = 0;
    uint32_t now = SDL_GetTicks();
    if (now - lastTick > 5000) {
      scePowerTick(PSP_POWER_TICK_SUSPEND); // no auto sleep mid-download
      lastTick = now;
    }
    Lock l(self->mu);
    self->st.done = done;
    self->st.total = total > 0 ? total : self->st.total;
    return !self->cancelCurrent && !self->quit;
  }

  void DoDownload(const std::string &key) {
    ZoteroBook book;
    bool found = false;
    {
      Lock l(mu);
      for (const ZoteroBook &b : shelf.books)
        if (b.key == key) {
          book = b;
          found = true;
        }
      st.total = book.size;
    }
    std::string err;
    if (!found)
      err = "This book is no longer in your calibre library";
    if (err.empty())
      EnsureOnline(err);
    if (err.empty())
      EnsureLibrary(err);
    if (err.empty()) {
      {
        Lock l(mu);
        st.phase = RemoteLib::DOWNLOADING;
      }
      mkdir("books", 0777);
      int id = atoi(key.c_str());
      DebugLogger::Log("Calibre: downloading book %d (%lld bytes)", id,
                       book.size);
      Http::Response r;
      // Calibre may rewrite the file's metadata as it sends it, so the
      // size and checksum are not checked against the listing.
      bool ok = Http::Download(CalibreApi::DownloadUrl(cfg, lib, id),
                               CalibreApi::Headers(cfg), LocalPath(key), "",
                               OnProgress, this, r);
      if (ok) {
        FetchPosition(id); // started on the computer: open there
        Lock l(mu);
        st.failed.erase(key);
        st.filesSerial++;
        SetMessage("Downloaded " + book.title, false);
        return;
      }
      Lock l(mu);
      if (cancelCurrent || quit) {
        st.failed.erase(key);
        return;
      }
      err = Describe(r);
    }
    DebugLogger::Log("Calibre: download of %s failed: %s", key.c_str(),
                     err.c_str());
    Lock l(mu);
    st.failed[key] = err;
    SetMessage(err, true);
  }

  static int WorkerMain(void *self) {
    ((CalibrePlugin *)self)->Worker();
    return 0;
  }

  void Worker() {
    SDL_LockMutex(mu);
    while (!quit) {
      if (sendWanted && !refreshWanted) {
        sendWanted = false;
        SDL_UnlockMutex(mu);
        SendPlaces();
        SDL_LockMutex(mu);
        continue;
      }
      if (!refreshWanted && st.queue.empty()) {
        st.phase = RemoteLib::IDLE;
        if (!screenOpen && st.online) {
          st.online = false;
          SDL_UnlockMutex(mu);
          Net::Disconnect(Net::kClientCalibre); // save battery
          DebugLogger::Log("Calibre: Wi-Fi released");
          SDL_LockMutex(mu);
          continue;
        }
        SDL_CondWaitTimeout(cv, mu, 2000);
        continue;
      }
      if (refreshWanted) {
        refreshWanted = false;
        SDL_UnlockMutex(mu);
        DoRefresh();
        if (Net::IsConnected() && !lib.empty())
          FetchPositions();
        SDL_LockMutex(mu);
        continue;
      }
      std::string key = st.queue.front();
      st.queue.erase(st.queue.begin());
      st.current = key;
      st.done = 0;
      st.total = -1;
      cancelCurrent = false;
      SDL_UnlockMutex(mu);
      DoDownload(key);
      SDL_LockMutex(mu);
      st.current.clear();
    }
    SDL_UnlockMutex(mu);
    workerDone = true;
  }

  std::string dir = "plugins/calibre";
  CalibreConfig cfg;
  std::string lib; // the library id on the server (worker only)
  SDL_mutex *mu = nullptr;
  SDL_cond *cv = nullptr;
  SDL_Thread *thread = nullptr;
  volatile bool workerDone = false;

  // Guarded by mu.
  bool quit = false, refreshWanted = false, screenOpen = false;
  bool cancelCurrent = false, sendWanted = false, sending = false;
  uint32_t lastListed = 0;
  RemoteLib::Status st;
  ZoteroShelf shelf;
  std::map<int, CalibrePosition> remote; // newest from another device
  std::map<int, double> seen;            // epoch moved to or sent past
  std::map<int, BookPlace> toSend;
};

} // namespace

Plugin *NewCalibrePlugin() { return new CalibrePlugin(); }
