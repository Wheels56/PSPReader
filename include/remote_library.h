#pragma once

// A library of books on another machine (Zotero's servers, a Calibre
// server) as the library screen (library_screen.h) shows it. A plugin's
// background service lists it, downloads books from it into books/ and
// removes them again; the screen reads a copy of its status every frame.
//
// The listing uses the shelf format of zotero_shelf.h (ZoteroShelf,
// ZoteroBook), which any source can fill: key, title, creators, year,
// size, and "collections" for the L/R filter.

#include "zotero_shelf.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace RemoteLib {

enum Phase { IDLE, CONNECTING, LISTING, DOWNLOADING };

struct Status {
  bool configured = false;   // the plugin's settings are complete
  Phase phase = IDLE;
  bool online = false;
  std::string message;       // last notable event or error, for the screen
  bool messageIsError = false;
  int messageSerial = 0;     // bumps with each new message
  int shelfSerial = 0;       // bumps when the list changes
  int filesSerial = 0;       // bumps when a book is added to or removed from books/
  bool listed = false;       // listed from the source this session
  bool canWrite = false;     // positions may be sent back to the source
  int positionsSent = 0;     // bumps each time the source accepts a position
  std::string current;       // key being downloaded
  long long done = 0, total = -1;
  std::vector<std::string> queue;            // keys waiting to download
  std::map<std::string, std::string> failed; // key -> why the last try failed
  bool Busy() const { return phase != IDLE || !queue.empty(); }
  bool Pending(const std::string &key) const {
    return current == key ||
           std::find(queue.begin(), queue.end(), key) != queue.end();
  }
};

} // namespace RemoteLib

class RemoteLibrary {
public:
  virtual ~RemoteLibrary() {}

  // "Zotero": the screen's title and the name in its messages.
  virtual const char *Name() const = 0;
  // Shown when the settings are incomplete, and when the source has no
  // EPUBs at all.
  virtual const char *SetupHint() const = 0;
  virtual const char *EmptyHint() const = 0;
  // Shown for a book whose file the source does not have yet
  // (ZoteroBook::Uploaded() false). Sources that always have the file can
  // keep the default.
  virtual const char *NotUploadedHint() const { return ""; }

  virtual RemoteLib::Status GetStatus() = 0;
  virtual ZoteroShelf GetShelf() = 0;
  // The screen opened or closed: opening lists the library again when it
  // is old; closing lets Wi-Fi go off once nothing else needs it.
  virtual void SetScreenOpen(bool open) = 0;
  virtual void Refresh() = 0;
  virtual void Download(const std::string &key) = 0;
  // Stops a queued or running download.
  virtual void Cancel(const std::string &key) = 0;
  // Deletes a downloaded book. False if there was nothing to delete.
  virtual bool Remove(const std::string &key) = 0;
  virtual bool IsDownloaded(const std::string &key) = 0;
  // Where a downloaded book lives, e.g. "books/zotero-KEY.epub".
  virtual std::string LocalPath(const std::string &key) = 0;
};
