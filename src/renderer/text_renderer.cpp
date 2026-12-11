#include "text_renderer.h"
#include "debug_logger.h"
#include "script_runs.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

namespace {

// Bundled font files per family and face. Missing bold/italic files fall
// back to the regular file with SDL_ttf's synthetic styling.
const char *kFamilyFiles[2][kFaceCount] = {
    // FontFamily::SERIF
    {"fonts/PTSerif-Regular.ttf", "fonts/PTSerif-Bold.ttf",
     "fonts/PTSerif-Italic.ttf", "fonts/PTSerif-BoldItalic.ttf"},
    // FontFamily::SANS
    {"fonts/Inter-Regular.ttf", "fonts/Inter-Bold.ttf",
     "fonts/Inter-Italic.ttf", "fonts/Inter-BoldItalic.ttf"},
};
// Script fallback fonts per ScriptFont (after SCRIPT_PRIMARY) and face.
// Hebrew has no italic: italic faces use the upright files.
const char *kScriptFiles[SCRIPT_FONT_COUNT][kFaceCount] = {
    {"", "", "", ""},
    {"fonts/NotoSerifExtra-Regular.ttf", "fonts/NotoSerifExtra-Bold.ttf",
     "fonts/NotoSerifExtra-Italic.ttf", "fonts/NotoSerifExtra-BoldItalic.ttf"},
    {"fonts/NotoSerifHebrew-Regular.ttf", "fonts/NotoSerifHebrew-Bold.ttf",
     "fonts/NotoSerifHebrew-Regular.ttf", "fonts/NotoSerifHebrew-Bold.ttf"},
    {"fonts/NotoSansMath-Fraktur.ttf", "", "", ""},
    {"fonts/DroidSansFallback.ttf", "", "", ""},
};

bool PrimaryHas(uint32_t cp, void *ctx) {
  return TTF_GlyphIsProvided32((TTF_Font *)ctx, cp) != 0;
}

int SyntheticStyle(int face) {
  int s = TTF_STYLE_NORMAL;
  if (face & FACE_BOLD)
    s |= TTF_STYLE_BOLD;
  if (face & FACE_ITALIC)
    s |= TTF_STYLE_ITALIC;
  return s;
}

// Font files read into memory, shared by every size and style opened
// from them. Opening each TTF_Font from its file kept one file handle
// open per font; a real PSP runs out after a few dozen, and then fonts
// fail to open ("is not a regular file or pipe") and text goes missing.
// Reading once is also faster than re-reading on every size change.
std::map<std::string, std::vector<char>> g_fontData;
// Larger files (the CJK fallback) stay on the Memory Stick: one handle,
// and the memory is kept for books.
const long kMaxInMemory = 2 * 1024 * 1024;

TTF_Font *OpenFile(const std::string &path, int size) {
  if (path.empty())
    return nullptr;
  auto it = g_fontData.find(path);
  if (it == g_fontData.end()) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) {
      TTF_SetError("Couldn't open %s", path.c_str());
      return nullptr;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > kMaxInMemory) {
      fclose(f);
      return TTF_OpenFont(path.c_str(), size);
    }
    std::vector<char> data(n);
    bool ok = fread(data.data(), 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok) {
      TTF_SetError("Couldn't read %s", path.c_str());
      return nullptr;
    }
    it = g_fontData.emplace(path, std::move(data)).first;
  }
  SDL_RWops *rw = SDL_RWFromConstMem(it->second.data(),
                                     (int)it->second.size());
  return rw ? TTF_OpenFontRW(rw, 1, size) : nullptr;
}

} // namespace

TextRenderer::TextRenderer()
    : renderer(nullptr), fontScale(1.0f), currentMode(FontMode::SMART),
      family(FontFamily::SERIF) {
  for (int fam = 0; fam < 2; fam++)
    for (int f = 0; f < kFaceCount; f++)
      familyFiles[fam][f] = kFamilyFiles[fam][f];
  memset(primary, 0, sizeof(primary));
  memset(script, 0, sizeof(script));
  memset(primaryTried, 0, sizeof(primaryTried));
  memset(scriptTried, 0, sizeof(scriptTried));
}

TextRenderer::~TextRenderer() { Shutdown(); }

bool TextRenderer::Initialize(SDL_Renderer *sdlRenderer) {
  renderer = sdlRenderer;
  if (TTF_Init() == -1) {
    DebugLogger::Log("TTF_Init failed: %s", TTF_GetError());
    return false;
  }
  return true;
}

void TextRenderer::Shutdown() {
  CleanupCache();
  ClearMetricsCache();
  CloseFonts();
  if (TTF_WasInit())
    TTF_Quit();
}

void TextRenderer::CloseFonts() {
  for (int s = 0; s < kStyleCount; s++) {
    for (int f = 0; f < kFaceCount; f++) {
      if (primary[s][f])
        TTF_CloseFont(primary[s][f]);
      primary[s][f] = nullptr;
      primaryTried[s][f] = false;
      for (int k = 0; k < SCRIPT_FONT_COUNT; k++) {
        if (script[k][s][f])
          TTF_CloseFont(script[k][s][f]);
        script[k][s][f] = nullptr;
        scriptTried[k][s][f] = false;
      }
    }
  }
  g_fontData.clear(); // no font uses the copies any more
}

void TextRenderer::CleanupCache() {
  for (auto &pair : cache) {
    if (pair.second.texture) {
      SDL_DestroyTexture(pair.second.texture);
    }
  }
  cache.clear();
  lruList.clear();
}

void TextRenderer::ClearCache() { CleanupCache(); }

void TextRenderer::ClearMetricsCache() {
  metricsCache.clear();
  metricsLruList.clear();
}

void TextRenderer::SetFontMode(FontMode mode) {
  if (currentMode != mode) {
    currentMode = mode;
    ClearCache();
    ClearMetricsCache();
  }
}

void TextRenderer::SetFontFamily(FontFamily fam) {
  if (family == fam)
    return;
  family = fam;
  CloseFonts();
  ClearCache();
  ClearMetricsCache();
}

void TextRenderer::SetCustomFamily(const std::string files[kFaceCount]) {
  bool changed = false;
  for (int f = 0; f < kFaceCount; f++) {
    std::string &slot = familyFiles[(int)FontFamily::CUSTOM][f];
    if (slot != files[f]) {
      slot = files[f];
      changed = true;
    }
  }
  if (changed && family == FontFamily::CUSTOM) {
    CloseFonts();
    ClearCache();
    ClearMetricsCache();
  }
}

int TextRenderer::PixelSize(TextStyle style) const {
  static const int kBase[kStyleCount] = {18, 26, 22, 19, 34, 14};
  int base = kBase[(int)style];
  // UI chrome (headers, footers, menus) keeps a fixed size so it stays
  // readable and on-screen at any reading size.
  int size = (style == TextStyle::SMALL) ? base : (int)(base * fontScale);
  if (size < 8)
    size = 8;
  return size;
}

bool TextRenderer::LoadFont(float scale) {
  if (fontScale == scale && IsValid())
    return true;

  CloseFonts();
  ClearCache();
  ClearMetricsCache();
  fontScale = scale;
  return IsValid();
}

bool TextRenderer::IsValid() {
  return GetPrimary(TextStyle::NORMAL, FACE_REGULAR) != nullptr;
}

TTF_Font *TextRenderer::GetPrimary(TextStyle style, int face) {
  int s = (int)style;
  if (primaryTried[s][face])
    return primary[s][face];
  primaryTried[s][face] = true;

  int size = PixelSize(style);
  // UI text always uses the sans family.
  int fam = (style == TextStyle::SMALL) ? (int)FontFamily::SANS : (int)family;

  TTF_Font *font = OpenFile(familyFiles[fam][face], size);
  if (!font && face != FACE_REGULAR) {
    // No dedicated file for this face: synthesize from the regular one.
    font = OpenFile(familyFiles[fam][FACE_REGULAR], size);
    if (font)
      TTF_SetFontStyle(font, SyntheticStyle(face));
  }
  if (!font && fam != (int)FontFamily::SANS) {
    // Family missing or unreadable (e.g. a broken custom font): fall back
    // to the bundled sans.
    DebugLogger::Log("Font family %d face %d unavailable, using Inter", fam,
                     face);
    font = OpenFile(familyFiles[(int)FontFamily::SANS][face], size);
    if (!font) {
      font = OpenFile(familyFiles[(int)FontFamily::SANS][FACE_REGULAR],
                      size);
      if (font)
        TTF_SetFontStyle(font, SyntheticStyle(face));
    }
  }
  if (!font) {
    DebugLogger::Log("Failed loading font style %d face %d: %s", s, face,
                     TTF_GetError());
    return nullptr;
  }
  TTF_SetFontHinting(font, style == TextStyle::SMALL ? TTF_HINTING_NORMAL
                                                     : TTF_HINTING_LIGHT);
  primary[s][face] = font;
  return font;
}

TTF_Font *TextRenderer::GetScript(int k, TextStyle style, int face) {
  if (k <= SCRIPT_PRIMARY || k >= SCRIPT_FONT_COUNT)
    return nullptr;
  int s = (int)style;
  if (scriptTried[k][s][face])
    return script[k][s][face];
  scriptTried[k][s][face] = true;
  int size = PixelSize(style);
  TTF_Font *font = OpenFile(kScriptFiles[k][face], size);
  if (!font && face != FACE_REGULAR) {
    font = OpenFile(kScriptFiles[k][FACE_REGULAR], size);
    if (font)
      TTF_SetFontStyle(font, SyntheticStyle(face));
  }
  if (!font) {
    DebugLogger::Log("Script font %d face %d unavailable", k, face);
    return nullptr;
  }
  if (k == SCRIPT_HEBREW) {
    // HarfBuzz shapes the word right to left and places the points.
    TTF_SetFontDirection(font, TTF_DIRECTION_RTL);
    TTF_SetFontScriptName(font, "Hebr");
  }
  TTF_SetFontHinting(font, TTF_HINTING_LIGHT);
  script[k][s][face] = font;
  return font;
}

TTF_Font *TextRenderer::GetFallback(TextStyle style, int face) {
  return GetScript(SCRIPT_CJK, style, face);
}

TTF_Font *TextRenderer::PickFont(const char *text, TextStyle style,
                                 int face) {
  if (face < 0 || face >= kFaceCount)
    face = FACE_REGULAR;
  if (currentMode == FontMode::FALLBACK_ONLY) {
    TTF_Font *f = GetFallback(style, face);
    return f ? f : GetPrimary(style, face);
  }
  (void)text;
  return GetPrimary(style, face);
}

TTF_Font *TextRenderer::RunFont(int k, TextStyle style, int face) {
  TTF_Font *f = (k == SCRIPT_PRIMARY) ? nullptr : GetScript(k, style, face);
  if (!f && k != SCRIPT_PRIMARY && k != SCRIPT_EXTRA)
    f = GetScript(SCRIPT_EXTRA, style, face); // e.g. Fraktur file missing
  return f ? f : GetPrimary(style, face);
}

bool TextRenderer::SplitRuns(const char *text, TextStyle style, int face,
                             std::vector<ScriptRun> &runs) {
  if (currentMode != FontMode::SMART)
    return false;
  if (face < 0 || face >= kFaceCount)
    face = FACE_REGULAR;
  TTF_Font *p = GetPrimary(style, face);
  if (!p)
    return false;
  return ScriptRuns::Split(text, PrimaryHas, p, runs);
}

SDL_Surface *TextRenderer::RenderSurface(const char *text, TextStyle style,
                                         int face) {
  SDL_Color white = {255, 255, 255, 255};
  std::vector<ScriptRun> runs;
  if (!SplitRuns(text, style, face, runs)) {
    TTF_Font *font = PickFont(text, style, face);
    return font ? TTF_RenderUTF8_Blended(font, text, white) : nullptr;
  }
  TTF_Font *base = GetPrimary(style, face);
  if (!base)
    return nullptr;
  // Render each run, then lay them side by side on the primary baseline.
  struct Piece {
    SDL_Surface *s;
    int x, y;
  };
  std::vector<Piece> pieces;
  int ascent = TTF_FontAscent(base);
  int height = TTF_FontHeight(base);
  int x = 0, width = 0;
  std::string part;
  std::vector<int> order;
  std::vector<bool> mirror;
  ScriptRuns::VisualOrder(text, runs, order, mirror);
  for (int idx : order) {
    const ScriptRun &r = runs[idx];
    part.assign(text + r.start, r.len);
    if (mirror[idx])
      ScriptRuns::MirrorBrackets(&part[0]);
    TTF_Font *f = RunFont(r.font, style, face);
    int w = 0, h = 0;
    TTF_SizeUTF8(f, part.c_str(), &w, &h);
    SDL_Surface *s = TTF_RenderUTF8_Blended(f, part.c_str(), white);
    if (s) {
      Piece pc = {s, x, ascent - TTF_FontAscent(f)};
      pieces.push_back(pc);
      if (x + s->w > width)
        width = x + s->w;
    }
    x += w;
  }
  if (x > width)
    width = x;
  SDL_Surface *out = nullptr;
  if (width > 0)
    out = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32,
                                         SDL_PIXELFORMAT_ARGB8888);
  for (Piece &pc : pieces) {
    if (out) {
      // Copy pixels and alpha as they are; the runs do not overlap.
      SDL_SetSurfaceBlendMode(pc.s, SDL_BLENDMODE_NONE);
      SDL_Rect dst = {pc.x, pc.y, pc.s->w, pc.s->h};
      SDL_BlitSurface(pc.s, NULL, out, &dst);
    }
    SDL_FreeSurface(pc.s);
  }
  return out;
}

int TextRenderer::MeasureRaw(const char *text, TextStyle style, int face) {
  std::vector<ScriptRun> runs;
  int w = 0, h = 0;
  if (!SplitRuns(text, style, face, runs)) {
    TTF_Font *font = PickFont(text, style, face);
    if (!font || TTF_SizeUTF8(font, text, &w, &h) != 0)
      return -1;
    return w;
  }
  int total = 0;
  std::string part;
  for (const ScriptRun &r : runs) {
    part.assign(text + r.start, r.len);
    if (TTF_SizeUTF8(RunFont(r.font, style, face), part.c_str(), &w, &h) ==
        0)
      total += w;
  }
  return total;
}

uint64_t TextRenderer::GetCacheKey(const char *text, TextStyle style,
                                   int face) {
  uint64_t hash = 14695981039346656037ULL;
  hash ^= (uint64_t)style;
  hash *= 1099511628211ULL;
  hash ^= (uint64_t)currentMode;
  hash *= 1099511628211ULL;
  hash ^= (uint64_t)(face + 16 * (int)family);
  hash *= 1099511628211ULL;
  const unsigned char *u = (const unsigned char *)text;
  while (*u) {
    hash ^= *u++;
    hash *= 1099511628211ULL;
  }
  return hash;
}

void TextRenderer::RenderText(const char *text, int x, int y, uint32_t color,
                              TextStyle style, float angle, int face) {
  RenderTextWithKey(text, GetCacheKey(text, style, face), x, y, color, style,
                    angle, face);
}

void TextRenderer::RenderTextWithKey(const char *text, uint64_t key, int x,
                                     int y, uint32_t color, TextStyle style,
                                     float angle, int face) {
  if (!renderer || !text || text[0] == '\0')
    return;

  CachedTexture *cached = nullptr;

  auto it = cache.find(key);
  if (it != cache.end()) {
    cached = &it->second;
    // Update LRU: move to back
    lruList.splice(lruList.end(), lruList, cached->lruIt);
  } else {
    SDL_Surface *surface = RenderSurface(text, style, face);
    if (!surface)
      return;

    // Evict if cache full
    if (cache.size() >= MAX_CACHE_SIZE && !lruList.empty()) {
      uint64_t oldKey = lruList.front();
      lruList.pop_front();
      auto old = cache.find(oldKey);
      if (old != cache.end()) {
        if (old->second.texture)
          SDL_DestroyTexture(old->second.texture);
        cache.erase(old);
      }
    }

    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!texture) {
      SDL_FreeSurface(surface);
      return;
    }

    lruList.push_back(key);
    CachedTexture newEntry = {texture, surface->w, surface->h,
                              std::prev(lruList.end())};
    cache[key] = newEntry;
    cached = &cache[key];
    SDL_FreeSurface(surface);
  }

  uint8_t r = (color >> 0) & 0xFF;
  uint8_t g = (color >> 8) & 0xFF;
  uint8_t b = (color >> 16) & 0xFF;
  uint8_t a = (color >> 24) & 0xFF;

  SDL_SetTextureColorMod(cached->texture, r, g, b);
  SDL_SetTextureAlphaMod(cached->texture, a);

  SDL_Rect dstRect = {x, y, cached->w, cached->h};
  if (angle != 0.0f) {
    SDL_Point center = {0, 0};
    SDL_RenderCopyEx(renderer, cached->texture, NULL, &dstRect, (double)angle,
                     &center, SDL_FLIP_NONE);
  } else {
    SDL_RenderCopy(renderer, cached->texture, NULL, &dstRect);
  }
}

void TextRenderer::RenderTextCentered(const char *text, int y, uint32_t color,
                                      TextStyle style, float angle) {
  RenderTextCenteredWithKey(text, GetCacheKey(text, style), y, color, style,
                            angle);
}

void TextRenderer::RenderTextCenteredWithKey(const char *text, uint64_t key,
                                             int y, uint32_t color,
                                             TextStyle style, float angle) {
  int width = MeasureTextWidthWithKey(text, key, style);
  if (angle != 0.0f) {
    int tx = (272 - width) / 2;
    RenderTextWithKey(text, key, 480 - y, tx, color, style, angle);
  } else {
    int x = (480 - width) / 2;
    RenderTextWithKey(text, key, x, y, color, style, 0.0f);
  }
}

int TextRenderer::MeasureTextWidth(const char *text, TextStyle style,
                                   int face) {
  return MeasureTextWidthWithKey(text, GetCacheKey(text, style, face), style,
                                 face);
}

int TextRenderer::MeasureTextWidthWithKey(const char *text, uint64_t key,
                                          TextStyle style, int face) {
  if (!text || text[0] == '\0')
    return 0;

  auto it = metricsCache.find(key);
  if (it != metricsCache.end()) {
    metricsLruList.splice(metricsLruList.end(), metricsLruList,
                          it->second.lruIt);
    return it->second.width;
  }

  int w = MeasureRaw(text, style, face);
  if (w >= 0) {
    // Evict if metrics cache full
    if (metricsCache.size() >= MAX_METRICS_CACHE_SIZE &&
        !metricsLruList.empty()) {
      uint64_t oldKey = metricsLruList.front();
      metricsLruList.pop_front();
      metricsCache.erase(oldKey);
    }

    metricsLruList.push_back(key);
    metricsCache[key] = {w, std::prev(metricsLruList.end())};
    return w;
  }
  return 0;
}

int TextRenderer::GetLineHeight(TextStyle style) {
  TTF_Font *font = (currentMode == FontMode::FALLBACK_ONLY)
                       ? GetFallback(style, FACE_REGULAR)
                       : nullptr;
  if (!font)
    font = GetPrimary(style, FACE_REGULAR);
  if (!font)
    return 0;
  return TTF_FontHeight(font);
}

int TextRenderer::GetAscent(TextStyle style) {
  TTF_Font *font = GetPrimary(style, FACE_REGULAR);
  if (!font)
    return 0;
  return TTF_FontAscent(font);
}

// Colors are 0xAABBGGRR (red in the low byte).
void TextRenderer::SetTheme(Theme theme) {
  switch (theme) {
  case Theme::SEPIA:
    themeColors = ThemeColors(0xFFE3F1F8, // Background: warm paper #F8F1E3
                              0xFF36465B, // Text: brown #5B4636
                              0xFF1E2A3B, // Heading: dark brown
                              0xFF70869C, // Dimmed
                              0xFF2B6AC0  // Accent: amber-brown
    );
    break;
  case Theme::LIGHT:
    themeColors = ThemeColors(0xFFFFFFFF, // Background: White
                              0xFF1E1E1E, // Text: Near Black
                              0xFF000000, // Heading: Black
                              0xFF8A8A8A, // Dimmed
                              0xFFFF7A00  // Accent: blue #007AFF
    );
    break;
  case Theme::GRAY:
    themeColors = ThemeColors(0xFF4D4A4A, // Background: slate #4A4A4D
                              0xFFE5E5E5, // Text
                              0xFFFFFFFF, // Heading
                              0xFFA8A8A8, // Dimmed
                              0xFF0A9FFF  // Accent: orange #FF9F0A
    );
    break;
  case Theme::NIGHT:
  default:
    themeColors = ThemeColors(0xFF121212, // Background: near black
                              0xFFCFCFCF, // Text: Light Gray
                              0xFFF0F0F0, // Heading
                              0xFF7A7A7A, // Dimmed
                              0xFF0A9FFF  // Accent: orange #FF9F0A
    );
    break;
  }
}
