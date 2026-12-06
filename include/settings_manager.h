#pragma once

#include "common_types.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct AppSettings {
  float fontScale = 1.0f;
  Theme theme = Theme::SEPIA;
  MarginPreset margin = MarginPreset::NORMAL;
  SpacingPreset spacing = SpacingPreset::NORMAL;
  bool showStatus = false; // clock + battery in the reader header
  FontFamily fontFamily = FontFamily::SERIF;
  bool justify = true;
  ParagraphStyle paragraphStyle = ParagraphStyle::INDENT;
  bool showProgress = true; // footer: pages left, percent, progress bar
  bool hyphenate = true;    // hyphenate long words (book language patterns)
  // Family name of the user font when fontFamily == CUSTOM (fonts/custom/).
  char customFont[64] = {0};
  // New fields go at the end: older config.bin files load their prefix.
};

// Pre-2.0 single-book progress record (progress.bin), read for migration.
struct LegacyBookProgress {
  char path[256];
  int chapterIndex;
  int wordIndex;
};

// Where the reader left off in one book.
struct BookRecord {
  std::string path;
  int chapter = -1; // -1: title page / never opened past it
  int word = 0;     // first word of the page being read
  float percent = 0.0f;
  uint32_t lastOpened = 0; // monotonic sequence number (higher = newer)
};

struct Bookmark {
  std::string path;
  int chapter = 0;
  int word = 0;
  float percent = 0.0f;
  std::string snippet;
};

class SettingsManager {
public:
  static SettingsManager &Get() {
    static SettingsManager instance;
    return instance;
  }

  void Load() {
    LoadSettings();
    LoadProgress();
    LoadBookmarks();
  }

  // Saves everything (settings + any pending progress/bookmarks).
  void Save() {
    SaveSettings();
    FlushProgress();
    if (bookmarksDirty)
      SaveBookmarks();
  }

  void SaveSettings() {
    FILE *f = fopen("config.bin", "wb");
    if (f) {
      uint32_t hdr[2] = {kSettingsMagic, (uint32_t)sizeof(AppSettings)};
      fwrite(hdr, sizeof(hdr), 1, f);
      fwrite(&settings, sizeof(AppSettings), 1, f);
      fclose(f);
    }
  }

  AppSettings &GetSettings() { return settings; }

  // --- Reading progress (one record per book) ---

  const BookRecord *FindRecord(const std::string &path) const {
    for (const auto &r : records)
      if (r.path == path)
        return &r;
    return nullptr;
  }

  // Updates the in-memory position; written to disk by FlushProgress()
  // (debounced by the caller so page turns don't hit the Memory Stick).
  void UpdateProgress(const std::string &path, int chapter, int word,
                      float percent) {
    BookRecord &r = Record(path);
    if (r.chapter == chapter && r.word == word && r.percent == percent)
      return;
    r.chapter = chapter;
    r.word = word;
    r.percent = percent;
    progressDirty = true;
  }

  // Marks a book as most recently opened.
  void TouchBook(const std::string &path) {
    BookRecord &r = Record(path);
    r.lastOpened = ++lastSequence;
    progressDirty = true;
  }

  bool ProgressDirty() const { return progressDirty; }

  void FlushProgress() {
    if (!progressDirty)
      return;
    FILE *f = fopen("progress.dat", "w");
    if (!f)
      return;
    fprintf(f, "# PSPReader progress v2: path chapter word percent seq\n");
    for (const auto &r : records)
      fprintf(f, "%s\t%d\t%d\t%.4f\t%u\n", r.path.c_str(), r.chapter, r.word,
              r.percent, (unsigned)r.lastOpened);
    fclose(f);
    progressDirty = false;
  }

  // --- Bookmarks ---

  std::vector<Bookmark> BookmarksFor(const std::string &path) const {
    std::vector<Bookmark> out;
    for (const auto &b : bookmarks)
      if (b.path == path)
        out.push_back(b);
    std::sort(out.begin(), out.end(), [](const Bookmark &a, const Bookmark &b) {
      return a.chapter != b.chapter ? a.chapter < b.chapter : a.word < b.word;
    });
    return out;
  }

  // Index into bookmarks of a bookmark in [wordStart, wordEnd) of the
  // chapter, or -1.
  int FindBookmark(const std::string &path, int chapter, int wordStart,
                   int wordEnd) const {
    for (size_t i = 0; i < bookmarks.size(); i++) {
      const Bookmark &b = bookmarks[i];
      if (b.path == path && b.chapter == chapter && b.word >= wordStart &&
          b.word < wordEnd)
        return (int)i;
    }
    return -1;
  }

  void AddBookmark(const Bookmark &b) {
    bookmarks.push_back(b);
    SaveBookmarks();
  }

  void RemoveBookmarkAt(int index) {
    if (index < 0 || index >= (int)bookmarks.size())
      return;
    bookmarks.erase(bookmarks.begin() + index);
    SaveBookmarks();
  }

  void RemoveBookmark(const Bookmark &b) {
    for (size_t i = 0; i < bookmarks.size(); i++) {
      if (bookmarks[i].path == b.path && bookmarks[i].chapter == b.chapter &&
          bookmarks[i].word == b.word) {
        RemoveBookmarkAt((int)i);
        return;
      }
    }
  }

private:
  static const uint32_t kSettingsMagic = 0x32524250; // "PBR2"

  SettingsManager() {}

  AppSettings settings;
  std::vector<BookRecord> records;
  std::vector<Bookmark> bookmarks;
  uint32_t lastSequence = 0;
  bool progressDirty = false;
  bool bookmarksDirty = false;

  BookRecord &Record(const std::string &path) {
    for (auto &r : records)
      if (r.path == path)
        return r;
    BookRecord r;
    r.path = path;
    records.push_back(r);
    return records.back();
  }

  void LoadSettings() {
    FILE *f = fopen("config.bin", "rb");
    if (!f)
      return;
    uint32_t hdr[2] = {0, 0};
    size_t got = fread(hdr, 1, sizeof(hdr), f);
    if (got == sizeof(hdr) && hdr[0] == kSettingsMagic && hdr[1] > 0 &&
        hdr[1] <= 4096) {
      // Fields are only ever appended, so a file from an older (smaller)
      // or newer (larger) build still yields the shared prefix.
      AppSettings s;
      size_t n = std::min<size_t>(hdr[1], sizeof(AppSettings));
      if (fread(&s, 1, n, f) == n)
        settings = s;
    } else {
      // Pre-2.0 config.bin: a raw dump of {float scale; int theme;
      // int margin; int spacing; bool showStatus}.
      fseek(f, 0, SEEK_SET);
      struct {
        float fontScale;
        int theme, margin, spacing;
        bool showStatus;
      } old;
      if (fread(&old, sizeof(old), 1, f) == 1) {
        if (old.fontScale >= 0.4f && old.fontScale <= 3.0f)
          settings.fontScale = old.fontScale;
        if (old.theme >= 0 && old.theme < kThemeCount)
          settings.theme = (Theme)old.theme;
        if (old.margin >= 0 && old.margin <= 2)
          settings.margin = (MarginPreset)old.margin;
        if (old.spacing >= 0 && old.spacing <= 2)
          settings.spacing = (SpacingPreset)old.spacing;
        settings.showStatus = old.showStatus;
      }
    }
    fclose(f);
    Sanitize();
  }

  void Sanitize() {
    if (!(settings.fontScale >= 0.4f && settings.fontScale <= 3.0f))
      settings.fontScale = 1.0f;
    if ((int)settings.theme < 0 || (int)settings.theme >= kThemeCount)
      settings.theme = Theme::SEPIA;
    if ((int)settings.margin < 0 || (int)settings.margin > 2)
      settings.margin = MarginPreset::NORMAL;
    if ((int)settings.spacing < 0 || (int)settings.spacing > 2)
      settings.spacing = SpacingPreset::NORMAL;
    if ((int)settings.fontFamily < 0 ||
        (int)settings.fontFamily >= kFontFamilyCount)
      settings.fontFamily = FontFamily::SERIF;
    settings.customFont[sizeof(settings.customFont) - 1] = 0;
    if ((int)settings.paragraphStyle < 0 || (int)settings.paragraphStyle > 1)
      settings.paragraphStyle = ParagraphStyle::INDENT;
  }

  void LoadProgress() {
    records.clear();
    FILE *f = fopen("progress.dat", "r");
    if (f) {
      char line[512];
      while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n')
          continue;
        char *fields[5];
        if (SplitTabs(line, fields, 5) < 5)
          continue;
        BookRecord r;
        r.path = fields[0];
        r.chapter = atoi(fields[1]);
        r.word = atoi(fields[2]);
        r.percent = (float)atof(fields[3]);
        r.lastOpened = (uint32_t)strtoul(fields[4], nullptr, 10);
        lastSequence = std::max(lastSequence, r.lastOpened);
        records.push_back(r);
      }
      fclose(f);
      return;
    }

    // Migrate the single-book progress.bin of older versions.
    f = fopen("progress.bin", "rb");
    if (f) {
      LegacyBookProgress old;
      if (fread(&old, sizeof(old), 1, f) == 1 && old.path[0]) {
        old.path[255] = '\0';
        BookRecord r;
        r.path = old.path;
        r.chapter = old.chapterIndex;
        r.word = old.wordIndex;
        r.lastOpened = ++lastSequence;
        records.push_back(r);
        progressDirty = true;
      }
      fclose(f);
    }
  }

  void LoadBookmarks() {
    bookmarks.clear();
    FILE *f = fopen("bookmarks.dat", "r");
    if (!f)
      return;
    char line[640];
    while (fgets(line, sizeof(line), f)) {
      if (line[0] == '#' || line[0] == '\n')
        continue;
      char *fields[5];
      int n = SplitTabs(line, fields, 5);
      if (n < 4)
        continue;
      Bookmark b;
      b.path = fields[0];
      b.chapter = atoi(fields[1]);
      b.word = atoi(fields[2]);
      b.percent = (float)atof(fields[3]);
      if (n >= 5)
        b.snippet = fields[4];
      bookmarks.push_back(b);
    }
    fclose(f);
  }

  void SaveBookmarks() {
    FILE *f = fopen("bookmarks.dat", "w");
    if (!f) {
      bookmarksDirty = true;
      return;
    }
    fprintf(f, "# PSPReader bookmarks v1: path chapter word percent "
               "snippet\n");
    for (const auto &b : bookmarks)
      fprintf(f, "%s\t%d\t%d\t%.4f\t%s\n", b.path.c_str(), b.chapter, b.word,
              b.percent, b.snippet.c_str());
    fclose(f);
    bookmarksDirty = false;
  }

  // Splits a line in place on tabs (newline stripped). Returns the count.
  static int SplitTabs(char *line, char **fields, int maxFields) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
      line[--len] = '\0';
    int n = 0;
    char *p = line;
    while (n < maxFields) {
      fields[n++] = p;
      char *tab = strchr(p, '\t');
      if (!tab)
        break;
      *tab = '\0';
      p = tab + 1;
    }
    return n;
  }
};
