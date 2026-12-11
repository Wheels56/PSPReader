#pragma once

// What the Zotero screen lists: one entry per EPUB in My Library, with
// the details of the book it belongs to, and the small cache file that
// lets the list show before Wi-Fi is up. Pure functions with no network
// or PSP dependency, so the host tests cover them.

#include "zotero_api.h"
#include <string>
#include <vector>

// Whether an EPUB has real text, judged from the text Zotero indexed:
// scanned books are page images with next to no text.
enum EpubFormat { FORMAT_UNKNOWN = 0, FORMAT_TEXT = 1, FORMAT_IMAGES = 2 };

struct ZoteroBook {
  std::string key;      // attachment key: what is downloaded
  std::string title;
  std::string creators; // "Gray", "Levine and Milgrom", "Ashley et al."
  std::string year;     // "2013", or empty
  std::vector<std::string> collections; // collection keys
  std::string md5;      // empty: the file is not in Zotero storage yet
  long long size = -1;  // bytes, -1 if unknown
  int version = 0;
  EpubFormat format = FORMAT_UNKNOWN;
  int formatVersion = -1; // the version `format` was found for
  bool Uploaded() const { return !md5.empty(); }
  bool ImagesOnly() const { return format == FORMAT_IMAGES; }
};

struct ZoteroShelf {
  int version = 0;                           // library version listed
  std::vector<ZoteroCollection> collections; // by name
  std::vector<ZoteroBook> books;             // by title
};

namespace Shelf {

// One book per EPUB attachment, taking title, creators, year and
// collections from its parent item. A standalone EPUB gets them from a
// Zotero-style file name, "Author - Year - Title.epub".
ZoteroShelf Build(const std::vector<ZoteroCollection> &collections,
                  const std::vector<ZoteroItem> &items,
                  const std::vector<ZoteroAttachment> &epubs, int version);

void FromFilename(const std::string &filename, std::string &title,
                  std::string &creators, std::string &year);

// The first four-digit year in a Zotero date ("2013-05-01", "May 2013").
std::string Year(const std::string &date);

// Where a downloaded book lives: "books/zotero-KEY.epub".
std::string LocalPath(const std::string &key);
// The attachment key of such a path, or "" for any other file.
std::string KeyFromPath(const std::string &path);

// The books shown for a collection filter (-1 for all books): indices
// into shelf.books.
std::vector<int> Filter(const ZoteroShelf &shelf, int collection);

// An EPUB with fewer characters of text than this is page images: less
// than one character per KB of file.
long long MinTextChars(long long size);
// The most bytes of Zotero's full-text reply worth reading: a reply
// longer than this already proves the book has text.
size_t FulltextLimit(long long size);
// Judges a full-text reply (FulltextUrl). UNKNOWN if it is not readable.
EpubFormat ClassifyFulltext(const std::string &json, long long size);
// Keeps formats already found for books whose file has not changed.
void CarryFormats(const ZoteroShelf &old, ZoteroShelf &fresh);

// "61.8 MB", "220 KB", "" when unknown.
std::string FormatSize(long long bytes);

// The cache file: a few tab-separated lines. Parse rejects anything that
// is not a complete cache, leaving `out` empty.
std::string Serialize(const ZoteroShelf &shelf);
bool Parse(const std::string &text, ZoteroShelf &out);

} // namespace Shelf
