#include "font_catalog.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <dirent.h>
#include <map>

namespace FontCatalog {

namespace {

std::string Lower(const std::string &s) {
  std::string out = s;
  for (auto &c : out)
    c = (char)tolower((unsigned char)c);
  return out;
}

bool IsSep(char c) { return c == '-' || c == '_' || c == ' '; }

// Style suffixes, longest first so "BoldItalic" wins over "Italic". Spaces,
// dashes and underscores inside a suffix are ignored when matching.
struct Suffix {
  const char *text;
  int face;
};
const Suffix kSuffixes[] = {
    {"bolditalic", BOLD_ITALIC}, {"boldoblique", BOLD_ITALIC},
    {"italicbold", BOLD_ITALIC}, {"regular", REGULAR},
    {"oblique", ITALIC},         {"italic", ITALIC},
    {"normal", REGULAR},         {"roman", REGULAR},
    {"bold", BOLD},              {"book", REGULAR},
};

// Matches `suffix` against the end of `stem`, skipping separators inside
// the stem. On a match sets *start to where the suffix begins in `stem`.
bool MatchSuffix(const std::string &stem, const char *suffix, size_t *start) {
  int i = (int)stem.size() - 1;
  for (int j = (int)strlen(suffix) - 1; j >= 0; j--) {
    while (i >= 0 && IsSep(stem[i]))
      i--;
    if (i < 0 || tolower((unsigned char)stem[i]) != suffix[j])
      return false;
    i--;
  }
  *start = (size_t)(i + 1);
  return true;
}

} // namespace

bool ParseName(const std::string &fileName, std::string *family, int *face) {
  size_t dot = fileName.rfind('.');
  if (dot == std::string::npos || dot == 0)
    return false;
  std::string ext = Lower(fileName.substr(dot + 1));
  if (ext != "ttf" && ext != "otf")
    return false;
  std::string stem = fileName.substr(0, dot);
  if (stem.empty() || stem[0] == '.') // macOS "._Font.ttf" resource forks
    return false;

  // Variable fonts are named like "Inter[opsz,wght].ttf": drop the axes.
  size_t bracket = stem.find('[');
  if (bracket != std::string::npos && bracket > 0)
    stem = stem.substr(0, bracket);

  int f = REGULAR;
  std::string fam = stem;
  for (const Suffix &s : kSuffixes) {
    size_t start;
    if (!MatchSuffix(stem, s.text, &start) || start == 0)
      continue;
    // The suffix must be its own word: after a separator, or a CamelCase
    // join ("LiterataBold"), not the tail of a name ("Sorbold").
    char before = stem[start - 1];
    bool camel = isupper((unsigned char)stem[start]) &&
                 !isupper((unsigned char)before);
    if (!IsSep(before) && !camel)
      continue;
    f = s.face;
    fam = stem.substr(0, start);
    break;
  }

  // Tidy the display name: separators become spaces, trimmed.
  for (auto &c : fam)
    if (c == '_' || c == '-')
      c = ' ';
  size_t a = fam.find_first_not_of(' ');
  size_t b = fam.find_last_not_of(' ');
  if (a == std::string::npos)
    return false;
  *family = fam.substr(a, b - a + 1);
  *face = f;
  return true;
}

std::vector<CustomFontFamily> Group(const std::vector<std::string> &fileNames,
                                    const std::string &dir) {
  std::vector<std::string> names = fileNames;
  std::sort(names.begin(), names.end()); // deterministic "first file wins"

  std::map<std::string, CustomFontFamily> byKey; // key: lower-case name
  for (const auto &n : names) {
    std::string fam;
    int face;
    if (!ParseName(n, &fam, &face))
      continue;
    CustomFontFamily &f = byKey[Lower(fam)];
    if (f.name.empty())
      f.name = fam;
    if (f.files[face].empty())
      f.files[face] = dir.empty() ? n : dir + "/" + n;
  }

  std::vector<CustomFontFamily> out;
  for (auto &kv : byKey) {
    CustomFontFamily &f = kv.second;
    // No regular face: promote the closest one so the family still works.
    if (f.files[REGULAR].empty()) {
      for (int alt : {ITALIC, BOLD, BOLD_ITALIC}) {
        if (!f.files[alt].empty()) {
          f.files[REGULAR] = f.files[alt];
          break;
        }
      }
    }
    out.push_back(f);
  }
  return out; // std::map keeps them sorted by lower-case name
}

std::vector<CustomFontFamily> Scan(const std::string &dir) {
  std::vector<std::string> names;
  DIR *d = opendir(dir.c_str());
  if (!d)
    return {};
  while (struct dirent *e = readdir(d))
    names.push_back(e->d_name);
  closedir(d);
  return Group(names, dir);
}

} // namespace FontCatalog
