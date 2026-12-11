#pragma once

// Zotero over Wi-Fi without freezing the screen: a background thread
// joins Wi-Fi, refreshes the list of EPUBs and downloads books one at a
// time from a queue. The screens read a copy of its status each frame.
//
// The list is cached in zotero_<user>.cache next to EBOOT.PBP, so it
// shows at once and offline. Wi-Fi is turned off again once the queue is
// empty and the Zotero screen is closed.

#include "zotero_shelf.h"
#include <map>
#include <string>
#include <vector>

namespace ZoteroService {

enum Phase { IDLE, CONNECTING, LISTING, DOWNLOADING };

struct Status {
  bool configured = false;   // zotero.txt has a key and user
  Phase phase = IDLE;
  bool online = false;
  std::string message;       // last notable event or error, for the screen
  bool messageIsError = false;
  int messageSerial = 0;     // bumps with each new message
  int shelfSerial = 0;       // bumps when the list changes
  int filesSerial = 0;       // bumps when a book is added to or removed from books/
  bool listed = false;       // listed from Zotero this session
  std::string current;       // key being downloaded
  long long done = 0, total = -1;
  std::vector<std::string> queue;            // keys waiting to download
  std::map<std::string, std::string> failed; // key -> why the last try failed
  bool Busy() const { return phase != IDLE || !queue.empty(); }
  bool Pending(const std::string &key) const;
};

// Reads zotero.txt and the cache and starts the thread. Call once.
void Start();
// Stops the thread, cancelling a download (at exit).
void Stop();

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

} // namespace ZoteroService
