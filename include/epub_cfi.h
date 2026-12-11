#pragma once

// EPUB CFIs, the reading positions Zotero stores ("lastPageIndex"), e.g.
//   /6/16!/4/2/2/4/6/28/2/1:0
// /6 is the <spine> in the package, /16 its 8th itemref (the chapter).
// After "!" the steps walk the chapter's XHTML from the root element:
// even steps are elements (2 = first), odd steps the text between them,
// and ":0" a character offset. Zotero also stores ranges,
//   /6/4!/4,/122:0,/122:1
// of which the start is used.
//
// PSPReader keeps a place as a chapter and a word, so a CFI is turned
// into a fraction of the chapter's text and back. Pure; host-tested.

#include <string>
#include <vector>

struct EpubCfi {
  int spineStep = 6;      // usually 6
  int itemref = -1;       // 0-based itemref in the spine
  std::vector<int> path;  // steps inside the chapter, from the root element
  int offset = 0;         // character offset in the text the path ends at
};

namespace Cfi {

// Accepts an optional "epubcfi(...)" wrapper, quotes, id assertions
// ("/4[body01]") and ranges. False if it is not a chapter position.
bool Parse(const std::string &text, EpubCfi &out);
// "/6/16!/4/2/1:0" (the offset only when the path ends in text).
std::string Format(const EpubCfi &cfi);

// How far through the chapter's body text (0..1) the position lies. A
// path that does not fit the document stops at the deepest step found.
// -1 if the XHTML cannot be read.
double ToFraction(const char *xhtml, size_t len, const std::vector<int> &path,
                  int offset);

// The position `fraction` (0..1) of the way through the body text.
bool FromFraction(const char *xhtml, size_t len, double fraction,
                  std::vector<int> &path, int &offset);

} // namespace Cfi
