// The Zotero plugin: the EPUBs in your Zotero library, downloaded over
// Wi-Fi, with reading positions shared with Zotero's reader. The work is
// done by ZoteroService (zotero_service.h); this file plugs it in.

#include "plugin.h"
#include "plugin_registry.h"
#include "zotero_client.h"
#include "zotero_service.h"
#include "zotero_shelf.h"

namespace {

class ZoteroPlugin : public RemoteLibraryPlugin {
public:
  const char *Id() const override { return "zotero"; }
  const char *Name() const override { return "Zotero"; }
  const char *Description() const override {
    return "EPUBs from your Zotero library, with your place kept in sync";
  }

  bool WantsNetwork(const std::string &dir) override {
    ZoteroConfig c;
    return ZoteroClient::LoadConfig(c, (dir + "/settings.txt").c_str()) &&
           c.Valid();
  }
  void Start(const std::string &dir) override {
    // Opt-in connection test ("selftest = 1"): writes selftest.txt.
    ZoteroClient::RunSelfTest(dir);
    ZoteroService::Start(dir);
  }
  bool Stop(int timeoutMs) override { return ZoteroService::Stop(timeoutMs); }

  // RemoteLibrary
  const char *SetupHint() const override {
    return "Put your API key in plugins/zotero/settings.txt (see PLUGINS.md)";
  }
  const char *EmptyHint() const override {
    return "Attach EPUB files to items in Zotero, then press Triangle";
  }
  const char *NotUploadedHint() const override {
    return "Not in Zotero storage yet: sync it from Zotero on your computer";
  }
  RemoteLib::Status GetStatus() override { return ZoteroService::GetStatus(); }
  ZoteroShelf GetShelf() override { return ZoteroService::GetShelf(); }
  void SetScreenOpen(bool open) override { ZoteroService::SetScreenOpen(open); }
  void Refresh() override { ZoteroService::Refresh(); }
  void Download(const std::string &key) override {
    ZoteroService::Download(key);
  }
  void Cancel(const std::string &key) override { ZoteroService::Cancel(key); }
  bool Remove(const std::string &key) override {
    return ZoteroService::Remove(key);
  }
  bool IsDownloaded(const std::string &key) override {
    return ZoteroService::IsDownloaded(key);
  }
  std::string LocalPath(const std::string &key) override {
    return Shelf::LocalPath(key);
  }

  // Reading positions: Zotero stores CFIs in the form PSPReader uses.
  bool OwnsBook(const std::string &path) override {
    return !Shelf::KeyFromPath(path).empty();
  }
  BookPlace TakePlace(const std::string &path) override {
    BookPlace p;
    p.cfi = ZoteroService::TakeZoteroPosition(Shelf::KeyFromPath(path));
    return p;
  }
  void SavePlace(const std::string &path, const BookPlace &place) override {
    if (!place.cfi.empty())
      ZoteroService::SavePosition(Shelf::KeyFromPath(path), place.cfi);
    pendingSend = !place.cfi.empty() && GetStatus().canWrite;
  }
  bool HasPlacesToSend() override { return pendingSend; }
  void FinishSending(int timeoutMs) override {
    ZoteroService::FinishSync(timeoutMs);
    pendingSend = false;
  }

private:
  bool pendingSend = false;
};

} // namespace

Plugin *NewZoteroPlugin() { return new ZoteroPlugin(); }
