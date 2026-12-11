#pragma once

// Reading positions shared with Zotero. Zotero keeps the place in each
// EPUB as a synced setting, "lastPageIndex_u_<attachment key>", holding
// an EPUB CFI (epub_cfi.h). PSPReader reads these settings when it lists
// the library and, with an API key that may write, sends its own place
// back after you leave a book.
//
// Which side wins: each setting has a version that changes on every
// write. A Zotero position is used when its version differs from the one
// PSPReader last saw or wrote itself (you read on the computer since);
// otherwise PSPReader's own place stands. Pure; host-tested.

#include "zotero_api.h"
#include <map>
#include <string>

struct SyncedPosition {
  std::string remote;    // Zotero's CFI, "" if none
  int remoteVersion = 0; // its setting version
  int seenVersion = 0;   // the remote version already acted on here
  std::string pending;   // PSPReader's CFI, waiting to be sent
};

struct SyncState {
  bool accessKnown = false;
  bool canWrite = false; // the API key may write to the library
  std::map<std::string, SyncedPosition> books; // by attachment key
};

namespace PositionSync {

std::string SettingName(const std::string &attachmentKey);
std::string SettingsUrl(const ZoteroConfig &c);
std::string SettingUrl(const ZoteroConfig &c, const std::string &attachmentKey);
std::string KeyUrl(); // what the API key may do

// {"lastPageIndex_u_KEY": {"value": "/6/..", "version": 9}, ...}: the
// EPUB positions (string values) by attachment key.
bool ParseSettings(const std::string &json,
                   std::map<std::string, std::pair<std::string, int>> &out);
// The "access" of /keys/current.
bool ParseKeyAccess(const std::string &json, bool &canWrite);
// The body for writing one setting.
std::string SettingBody(const std::string &cfi, int version);

// Takes in the positions listed by Zotero.
void Merge(SyncState &s,
           const std::map<std::string, std::pair<std::string, int>> &remote);
// The Zotero position to move to when opening a book, if it changed
// since it was last seen here; marks it seen. "" when there is none.
std::string TakeNewer(SyncState &s, const std::string &key);
// Records PSPReader's place to send. False if Zotero already has it.
bool SetPending(SyncState &s, const std::string &key, const std::string &cfi);
// A write was accepted as `version`.
void Sent(SyncState &s, const std::string &key, const std::string &cfi,
          int version);

std::string Serialize(const SyncState &s);
bool Parse(const std::string &text, SyncState &out);

} // namespace PositionSync
