#pragma once

#include "common_types.h"
#include "script_runs.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <iterator>
#include <list>
#include <stdint.h>
#include <string>
#include <unordered_map>
#include <vector>

enum class TextStyle {
  NORMAL,
  H1,    // Large header
  H2,    // Medium header
  H3,    // Small header
  TITLE, // Very large for title page
  SMALL  // For footer/status
};

enum class FontMode { SMART, INTER_ONLY, FALLBACK_ONLY };

// Font faces inside a family. Bold/italic come from real font files when
// present (fonts/<Family>-Bold.ttf etc.) and are synthesized by SDL_ttf
// from the regular face otherwise.
enum FontFace {
  FACE_REGULAR = 0,
  FACE_BOLD = 1,
  FACE_ITALIC = 2,
  FACE_BOLD_ITALIC = 3,
};

static const int kStyleCount = 6;
static const int kFaceCount = 4;

class TextRenderer {
public:
  TextRenderer();
  ~TextRenderer();

  bool Initialize(SDL_Renderer *sdlRenderer);
  void Shutdown();

  // Sets the scale for body text styles. SMALL (UI chrome) never scales.
  bool LoadFont(float scale);

  // Reading font family: SERIF (PT Serif), SANS (Inter) or CUSTOM, whose
  // files are set with SetCustomFamily(). UI text always uses Inter.
  void SetFontFamily(FontFamily family);
  FontFamily GetFontFamily() const { return family; }

  // Font file per face (regular, bold, italic, bold italic) for
  // FontFamily::CUSTOM. Empty entries are synthesized from the regular face.
  void SetCustomFamily(const std::string files[kFaceCount]);

  void SetFontMode(FontMode mode);

  void RenderText(const char *text, int x, int y, uint32_t color,
                  TextStyle style = TextStyle::NORMAL, float angle = 0.0f,
                  int face = FACE_REGULAR);
  void RenderTextWithKey(const char *text, uint64_t key, int x, int y,
                         uint32_t color, TextStyle style = TextStyle::NORMAL,
                         float angle = 0.0f, int face = FACE_REGULAR);

  void RenderTextCentered(const char *text, int y, uint32_t color,
                          TextStyle style = TextStyle::NORMAL,
                          float angle = 0.0f);
  void RenderTextCenteredWithKey(const char *text, uint64_t key, int y,
                                 uint32_t color,
                                 TextStyle style = TextStyle::NORMAL,
                                 float angle = 0.0f);

  int MeasureTextWidth(const char *text, TextStyle style = TextStyle::NORMAL,
                       int face = FACE_REGULAR);
  int MeasureTextWidthWithKey(const char *text, uint64_t key, TextStyle style,
                              int face = FACE_REGULAR);
  int GetLineHeight(TextStyle style = TextStyle::NORMAL);
  int GetAscent(TextStyle style = TextStyle::NORMAL);

  uint64_t GetCacheKey(const char *text, TextStyle style,
                       int face = FACE_REGULAR);

  float GetFontScale() const { return fontScale; }

  void ClearCache();
  void ClearMetricsCache();
  bool IsValid();

  void SetTheme(Theme theme);
  const ThemeColors &GetThemeColors() const { return themeColors; }

private:
  ThemeColors themeColors;
  SDL_Renderer *renderer;
  float fontScale;
  FontMode currentMode;
  FontFamily family;
  std::string familyFiles[kFontFamilyCount][kFaceCount];

  // Lazily opened fonts, indexed [style][face]. Script fonts (Greek and
  // extended Latin, Hebrew, Fraktur, CJK) are indexed [script][style][face]
  // by ScriptFont and only opened when a word needs them.
  TTF_Font *primary[kStyleCount][kFaceCount];
  bool primaryTried[kStyleCount][kFaceCount];
  TTF_Font *script[SCRIPT_FONT_COUNT][kStyleCount][kFaceCount];
  bool scriptTried[SCRIPT_FONT_COUNT][kStyleCount][kFaceCount];

  TTF_Font *GetPrimary(TextStyle style, int face);
  TTF_Font *GetScript(int scriptFont, TextStyle style, int face);
  TTF_Font *GetFallback(TextStyle style, int face);
  TTF_Font *PickFont(const char *text, TextStyle style, int face);
  int PixelSize(TextStyle style) const;

  // A word that mixes scripts is drawn as runs, each in its own font,
  // composed on the primary font's baseline. Returns false when the word
  // needs only one font (then PickFont's font draws it whole).
  bool SplitRuns(const char *text, TextStyle style, int face,
                 std::vector<ScriptRun> &runs);
  TTF_Font *RunFont(int scriptFont, TextStyle style, int face);
  SDL_Surface *RenderSurface(const char *text, TextStyle style, int face);
  int MeasureRaw(const char *text, TextStyle style, int face);

  struct CachedTexture {
    SDL_Texture *texture;
    int w, h;
    std::list<uint64_t>::iterator lruIt;
  };

  std::unordered_map<uint64_t, CachedTexture> cache;
  struct MetricsEntry {
    int width;
    std::list<uint64_t>::iterator lruIt;
  };
  std::unordered_map<uint64_t, MetricsEntry> metricsCache;
  std::list<uint64_t> metricsLruList;

  void CleanupCache();
  void CloseFonts();

  // Words are cached individually (justified text positions each word),
  // so the cache holds a few pages' worth of words.
  const size_t MAX_CACHE_SIZE = 450;
  const size_t MAX_METRICS_CACHE_SIZE = 2000;
  std::list<uint64_t> lruList;
};
