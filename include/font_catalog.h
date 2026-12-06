#pragma once

#include <string>
#include <vector>

// User-supplied reading fonts.
//
// Any .ttf / .otf file dropped into fonts/custom/ becomes selectable in
// Settings -> Font. Files are grouped into families by name, using the usual
// style suffixes:
//
//   Literata-Regular.ttf     Literata-Bold.ttf
//   Literata-Italic.ttf      Literata-BoldItalic.ttf
//
// Separators "-", "_" or " " (or a CamelCase join, "LiterataBold") all work,
// "Oblique" counts as italic, and "Roman"/"Book"/"Normal" as regular. A file
// with no suffix is the regular face. Missing faces are synthesized from the
// regular one, so a single file is enough.
struct CustomFontFamily {
  std::string name;     // display name, e.g. "Literata"
  std::string files[4]; // path per face (regular, bold, italic, bold
                        // italic); empty when the family has no such file
};

namespace FontCatalog {

// Face indices, matching FontFace in text_renderer.h.
enum { REGULAR = 0, BOLD = 1, ITALIC = 2, BOLD_ITALIC = 3 };

// Parses a font file name (no directory) into its family name and face.
// Returns false for files that are not .ttf/.otf fonts.
bool ParseName(const std::string &fileName, std::string *family, int *face);

// Groups font file names found in `dir` into families, sorted by name
// (case-insensitive). Pure: does not touch the file system.
std::vector<CustomFontFamily> Group(const std::vector<std::string> &fileNames,
                                    const std::string &dir);

// Lists `dir` and groups its fonts. Returns an empty list if the folder is
// missing.
std::vector<CustomFontFamily> Scan(const std::string &dir = "fonts/custom");

} // namespace FontCatalog
