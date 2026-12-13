// The plugin list, starting and stopping plugins, and the menu shared by
// plugins that bring in books (RemoteLibraryPlugin).

#include "plugin.h"
#include "debug_logger.h"
#include "library_screen.h"
#include "net.h"
#include "plugin_registry.h"

#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

namespace {

bool IsDir(const std::string &path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool IsFile(const std::string &path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && !S_ISDIR(st.st_mode);
}

// Copies, then deletes the original: the PSP's rename only renames a
// file within its own folder.
void Move(const std::string &from, const std::string &to) {
  FILE *in = fopen(from.c_str(), "rb");
  FILE *out = in ? fopen(to.c_str(), "wb") : nullptr;
  bool ok = in && out;
  char buf[4096];
  size_t n;
  while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
    ok = fwrite(buf, 1, n, out) == n;
  if (in)
    fclose(in);
  if (out)
    ok = fclose(out) == 0 && ok;
  if (ok) {
    remove(from.c_str());
    DebugLogger::Log("Plugins: moved %s to %s", from.c_str(), to.c_str());
  } else {
    if (out)
      remove(to.c_str());
    DebugLogger::Log("Plugins: could not move %s", from.c_str());
  }
}

// PSPReader 2.2 kept Zotero's files next to EBOOT.PBP. Moving zotero.txt
// into plugins/zotero/ switches the Zotero plugin on with the same key;
// the list cache and positions go with it.
void MigrateZotero() {
  if (!IsFile("zotero.txt") || IsFile("plugins/zotero/settings.txt"))
    return;
  mkdir("plugins", 0777);
  mkdir("plugins/zotero", 0777);
  Move("zotero.txt", "plugins/zotero/settings.txt");
  if (DIR *d = opendir(".")) {
    std::vector<std::string> names;
    while (struct dirent *e = readdir(d)) {
      std::string n = e->d_name;
      bool cache = n.size() > 13 && n.compare(0, 7, "zotero_") == 0 &&
                   (n.compare(n.size() - 6, 6, ".cache") == 0 ||
                    n.compare(n.size() - 10, 10, ".positions") == 0);
      if (cache)
        names.push_back(n);
    }
    closedir(d);
    for (const std::string &n : names)
      Move(n, "plugins/zotero/" + n);
  }
  remove("zotero_selftest.txt");
  if (IsFile("cacert.pem") && !IsFile("plugins/cacert.pem"))
    Move("cacert.pem", "plugins/cacert.pem");
}

std::vector<Plugin *> g_enabled;

} // namespace

const std::vector<Plugin *> &Plugins::BuiltIn() {
  static std::vector<Plugin *> all;
#ifndef PSPREADER_LITE
  if (all.empty()) {
    all.push_back(NewZoteroPlugin());
    all.push_back(NewCalibrePlugin());
  }
#endif
  return all;
}

const std::vector<Plugin *> &Plugins::Enabled() { return g_enabled; }

void Plugins::Init() {
  if (BuiltIn().empty())
    return; // the build without plugins
  MigrateZotero();
  g_enabled.clear();
  bool network = false;
  for (Plugin *p : BuiltIn()) {
    std::string dir = std::string("plugins/") + p->Id();
    if (!IsDir(dir))
      continue;
    g_enabled.push_back(p);
    network = p->WantsNetwork(dir) || network;
  }
  DebugLogger::Log("Plugins: %d of %d switched on", (int)g_enabled.size(),
                   (int)BuiltIn().size());
  // Load the Wi-Fi modules now, while the memory the heap leaves free is
  // still there: later the app's threads and the system use most of it.
  // This does not switch the radio on.
  if (network) {
    std::string err;
    if (!Net::Init(err))
      DebugLogger::Log("Net: early init failed: %s", err.c_str());
  }
}

void Plugins::Start() {
  for (Plugin *p : g_enabled)
    p->Start(std::string("plugins/") + p->Id());
}

bool Plugins::Stop(int timeoutMs) {
  bool all = true;
  for (Plugin *p : g_enabled) {
    bool ok = p->Stop(timeoutMs);
    DebugLogger::Log("Exit: %s stopped: %s", p->Name(), ok ? "yes" : "no");
    DebugLogger::Flush();
    all = all && ok;
  }
  return all;
}

Plugin *Plugins::Owner(const std::string &path) {
  for (Plugin *p : g_enabled)
    if (p->OwnsBook(path))
      return p;
  return nullptr;
}

// ---------------------------------------------------------------------------

RemoteLibraryPlugin::RemoteLibraryPlugin()
    : screen(new LibraryScreen(*this)) {}

RemoteLibraryPlugin::~RemoteLibraryPlugin() { delete screen; }

std::string RemoteLibraryPlugin::StatusLine() {
  RemoteLib::Status st = GetStatus();
  if (!st.configured)
    return "Set up needed";
  switch (st.phase) {
  case RemoteLib::CONNECTING:
    return "Joining Wi-Fi\xE2\x80\xA6";
  case RemoteLib::LISTING:
    return "Updating\xE2\x80\xA6";
  case RemoteLib::DOWNLOADING: {
    int pct = DownloadPercent();
    return pct >= 0 ? "Downloading " + std::to_string(pct) + "%"
                    : "Downloading";
  }
  default:
    break;
  }
  int books = (int)GetShelf().books.size();
  if (books > 0)
    return std::to_string(books) + (books == 1 ? " book" : " books");
  return st.online ? "Online" : "Ready";
}

int RemoteLibraryPlugin::DownloadPercent() {
  RemoteLib::Status st = GetStatus();
  if (st.phase != RemoteLib::DOWNLOADING || st.total <= 0)
    return -1;
  return (int)std::min(99LL, st.done * 100 / st.total);
}

std::string RemoteLibraryPlugin::TakeToast() {
  int sent = GetStatus().positionsSent;
  if (seenPositionsSent < 0 || sent == seenPositionsSent) {
    seenPositionsSent = sent;
    return "";
  }
  seenPositionsSent = sent;
  return std::string("Place saved to ") + Name();
}

void RemoteLibraryPlugin::Enter() { screen->Enter(); }
void RemoteLibraryPlugin::Leave() { screen->Leave(); }
PluginAction RemoteLibraryPlugin::Update(InputHandler &in) {
  return screen->Update(in);
}
void RemoteLibraryPlugin::Render(SDL_Renderer *r, TextRenderer &tr,
                                 uint32_t frame) {
  screen->Render(r, tr, frame);
}
