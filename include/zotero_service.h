#pragma once

// Zotero over Wi-Fi without freezing the screen: a background thread
// joins Wi-Fi, refreshes the list of EPUBs and downloads books one at a
// time from a queue. The screens read a copy of its status each frame.
//
// The list is cached in plugins/zotero/zotero_<user>.cache, so it
// shows at once and offline. Wi-Fi is turned off again once the queue is
// empty and the Zotero screen is closed.

#include "remote_library.h"
#include "zotero_shelf.h"
#include "zotero_sync.h"
#include <map>
#include <string>
#include <vector>

namespace ZoteroService {

// The status the library screen shows (remote_library.h).
using RemoteLib::Phase;
using RemoteLib::IDLE;
using RemoteLib::CONNECTING;
using RemoteLib::LISTING;
using RemoteLib::DOWNLOADING;
using Status = RemoteLib::Status;

// Reads `dir`/settings.txt and the cache kept in `dir` (the plugin's
// folder) and starts the thread. Call once.
void Start(const std::string &dir);
// Stops the thread, cancelling a download (at exit). False if it was
// still busy after timeoutMs: then leave the network as it is.
bool Stop(int timeoutMs = 5000);
// Waits up to timeoutMs for a position sync that is wanted or running to
// end (at exit, so the place you quit at reaches Zotero).
bool FinishSync(int timeoutMs);

Status GetStatus();
ZoteroShelf GetShelf();

// The Zotero screen opened or closed. Opening lists the library again
// when it has not been listed in the last 10 minutes.
void SetScreenOpen(bool open);
void Refresh();
void Download(const std::string &key);
// Stops a queued or running download.
void Cancel(const std::string &key);
// Deletes a downloaded book. False if there was nothing to delete.
bool Remove(const std::string &key);
bool IsDownloaded(const std::string &key);

// Reading positions (zotero_sync.h). Called when a downloaded book is
// opened: Zotero's position if it is newer than PSPReader's, else "".
std::string TakeZoteroPosition(const std::string &key);
// Called when leaving a downloaded book: remembers the place and, if the
// API key may write, sends it to Zotero in the background.
void SavePosition(const std::string &key, const std::string &cfi);

} // namespace ZoteroService
