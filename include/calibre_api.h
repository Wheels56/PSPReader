#pragma once

// Calibre's content server (calibre-server, or "Connect/share > Start
// Content server" in calibre): its settings file, URLs and replies, and
// the CFIs its browser viewer keeps reading positions in. Pure: no
// network or PSP code, so the host tests cover it.
//
// The endpoints used (calibre 5 and later):
//   GET  /ajax/library-info                     libraries, default one
//   GET  /ajax/search/LIB?query=formats:EPUB    book ids, paged
//   GET  /ajax/books/LIB?ids=1,2                 their details
//   GET  /get/EPUB/ID/LIB                       the file
//   GET  /book-get-last-read-position/LIB/ID-EPUB
//   POST /book-set-last-read-position/LIB/ID/EPUB  {device, cfi, pos_frac}

#include "zotero_shelf.h"
#include <string>
#include <vector>

// plugins/calibre/settings.txt, one "name = value" per line, # comments:
//   server = 192.168.1.20:8080   (or http://host:port, https://...)
//   library = Calibre Library    (optional: the server's default)
//   username = ...               (when the server asks for a login)
//   password = ...
//   wifi = 1                     (the PSP's saved network connection)
struct CalibreConfig {
  std::string baseUrl; // "http://192.168.1.20:8080", no trailing slash
  std::string library; // name or id as configured; "" for the default
  std::string username, password;
  int wifiProfile = 1;
  bool Valid() const { return !baseUrl.empty(); }
};

// A reading position as Calibre keeps it for one device.
struct CalibrePosition {
  std::string device;
  std::string cfi;      // Calibre's form, "epubcfi(/8/2/4/2/1:0)"
  double fraction = -1; // pos_frac: how far through the book, 0..1
  double epoch = 0;     // when it was saved (seconds, server clock)
};

namespace CalibreApi {

// The device name PSPReader saves positions under.
extern const char *const kDevice;

bool ParseConfig(const std::string &text, CalibreConfig &out);

// Percent-encodes a path segment or query value.
std::string Encode(const std::string &s);

std::string LibraryInfoUrl(const CalibreConfig &c);
// EPUB books, `num` from `offset`, by title.
std::string SearchUrl(const CalibreConfig &c, const std::string &lib,
                      int offset, int num);
std::string BooksUrl(const CalibreConfig &c, const std::string &lib,
                     const std::vector<int> &ids);
std::string DownloadUrl(const CalibreConfig &c, const std::string &lib,
                        int id);
std::string GetPositionUrl(const CalibreConfig &c, const std::string &lib,
                           int id);
std::string SetPositionUrl(const CalibreConfig &c, const std::string &lib,
                           int id);
// The login, as Http's kLogin entry, when a username is set.
std::vector<std::string> Headers(const CalibreConfig &c);

// The library id to use: the configured one, matched by id or name,
// else the server's default. False if the reply cannot be read or the
// configured library is not there (`err` says which).
bool PickLibrary(const std::string &json, const std::string &wanted,
                 std::string &lib, std::string &err);
// One page of /ajax/search: the ids on it and how many there are in all.
bool ParseSearch(const std::string &json, std::vector<int> &ids,
                 int &total);
// /ajax/books: one ZoteroBook per id that has an EPUB, in `ids` order.
// key is the id; collections are the book's tags, gathered into `tags`.
bool ParseBooks(const std::string &json, const std::vector<int> &ids,
                std::vector<ZoteroBook> &books,
                std::vector<ZoteroCollection> &tags);
// Builds the shelf: books as listed, tags sorted by name.
ZoteroShelf MakeShelf(std::vector<ZoteroBook> books,
                      std::vector<ZoteroCollection> tags);

// "books/calibre-12.epub", and back (-1 for other files).
std::string LocalPath(int id);
int IdFromPath(const std::string &path);

// /book-get-last-read-position: every device's position for the book.
bool ParsePositions(const std::string &json,
                    std::vector<CalibrePosition> &out);
// The newest position saved by another device, or nullptr.
const CalibrePosition *Newest(const std::vector<CalibrePosition> &all,
                              const std::string &notDevice);
// The newest epoch of all, 0 if none.
double NewestEpoch(const std::vector<CalibrePosition> &all);
// The body to POST to SetPositionUrl.
std::string PositionJson(const std::string &cfi, double fraction);

// Calibre's viewer keeps "epubcfi(/N/2/4/2/1:0)": N is the spine step,
// /2 the document's root element, then the path inside it. PSPReader's
// CFIs (epub_cfi.h) are Zotero's "/6/N!/4/2/1:0". "" if it cannot be
// converted.
std::string ToPspCfi(const std::string &calibreCfi);
std::string FromPspCfi(const std::string &pspCfi);

} // namespace CalibreApi
