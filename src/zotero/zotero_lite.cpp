// The Zotero and network entry points for the build without Zotero
// (make ZOTERO=0, the "PSPReader" package). Nothing here touches Wi-Fi:
// the EBOOT links no curl, Mbed TLS or network modules, and Zotero stays
// hidden because the status never reports it as configured.

#include "net.h"
#include "zotero_client.h"
#include "zotero_service.h"

#include <algorithm>

bool Net::Init(std::string &err) {
  err = "this build has no Wi-Fi support";
  return false;
}
void Net::Shutdown() {}

bool ZoteroClient::LoadConfig(ZoteroConfig &, const char *) { return false; }
void ZoteroClient::RunSelfTest() {}

namespace ZoteroService {

bool Status::Pending(const std::string &key) const {
  return current == key ||
         std::find(queue.begin(), queue.end(), key) != queue.end();
}

void Start() {}
bool Stop(int) { return true; }
bool FinishSync(int) { return true; }
Status GetStatus() { return Status(); }
ZoteroShelf GetShelf() { return ZoteroShelf(); }
void SetScreenOpen(bool) {}
void Refresh() {}
void Download(const std::string &) {}
void Cancel(const std::string &) {}
bool Remove(const std::string &) { return false; }
bool IsDownloaded(const std::string &) { return false; }
std::string TakeZoteroPosition(const std::string &) { return ""; }
void SavePosition(const std::string &, const std::string &) {}

} // namespace ZoteroService
