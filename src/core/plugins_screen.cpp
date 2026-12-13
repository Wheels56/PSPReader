#include "plugins_screen.h"
#include "library_screen.h"

#include <algorithm>
#include <cstdio>

namespace {

const int kTop = 44;
const int kRowH = 46;
const int kRows = 4;
const int kFooterY = 234;

// Text colours are 0xAABBGGRR.
const uint32_t kWhite = 0xFFFFFFFF;
const uint32_t kGray = 0xFF999999;
const uint32_t kOrange = 0xFF0A9FFF;

void Fill(SDL_Renderer *r, int x, int y, int w, int h, Uint8 R, Uint8 G,
          Uint8 B, Uint8 A) {
  SDL_SetRenderDrawColor(r, R, G, B, A);
  SDL_Rect rc = {x, y, w, h};
  SDL_RenderFillRect(r, &rc);
}

std::string Fit(TextRenderer &tr, const std::string &s, int maxW,
                TextStyle style, int face = FACE_REGULAR) {
  std::string out = s;
  if (tr.MeasureTextWidth(out.c_str(), style, face) <= maxW)
    return out;
  while (!out.empty()) {
    size_t n = out.size() - 1;
    while (n > 0 && ((unsigned char)out[n] & 0xC0) == 0x80)
      n--;
    out.resize(n);
    std::string t = out + "\xE2\x80\xA6";
    if (tr.MeasureTextWidth(t.c_str(), style, face) <= maxW)
      return t;
  }
  return out;
}

} // namespace

void PluginsScreen::Enter() {
  int n = (int)Plugins::Enabled().size();
  if (sel >= n)
    sel = 0;
}

PluginsScreen::Action PluginsScreen::Update(InputHandler &in) {
  Action act;
  const std::vector<Plugin *> &list = Plugins::Enabled();
  int n = (int)list.size();
  if (in.CirclePressed() || in.StartPressed() || in.TrianglePressed()) {
    act.kind = Action::BACK;
    return act;
  }
  if (in.DownPressed())
    sel = std::min(n - 1, sel + 1);
  if (in.UpPressed())
    sel = std::max(0, sel - 1);
  if (sel < 0)
    sel = 0;
  if (in.CrossPressed() && sel < n) {
    act.kind = Action::OPEN;
    act.plugin = list[sel];
  }
  return act;
}

void PluginsScreen::Render(SDL_Renderer *r, TextRenderer &tr,
                           uint32_t frame) {
  DrawShelfBackdrop(r);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
  tr.RenderText("Plugins", 40, 14, kWhite, TextStyle::SMALL, 0.0f,
                FACE_BOLD);
  SDL_SetRenderDrawColor(r, 255, 255, 255, 40);
  SDL_RenderDrawLine(r, 20, 36, 460, 36);

  const std::vector<Plugin *> &list = Plugins::Enabled();
  int n = (int)list.size();
  if (n == 0) {
    tr.RenderTextCentered("No plugins installed", 100, 0xFFDDDDDD);
    tr.RenderTextCentered("Make a folder for one in PSPReader/plugins/,",
                          128, kGray, TextStyle::SMALL);
    tr.RenderTextCentered("such as plugins/zotero (see PLUGINS.md)", 146,
                          kGray, TextStyle::SMALL);
  }

  if (sel < scroll)
    scroll = sel;
  if (sel >= scroll + kRows)
    scroll = sel - kRows + 1;
  for (int row = 0; row < kRows && scroll + row < n; row++) {
    int idx = scroll + row;
    Plugin *p = list[idx];
    int y = kTop + row * kRowH;
    if (idx == sel) {
      Fill(r, 20, y, 440, kRowH - 4, 255, 255, 255, 28);
      float pulse = (SDL_sinf(frame * 0.12f) + 1.0f) * 0.5f;
      Fill(r, 20, y, 3, kRowH - 4, 255, 159, 10, 150 + (int)(pulse * 105));
    }
    std::string status = p->StatusLine();
    int statusW = 0;
    if (!status.empty()) {
      statusW = tr.MeasureTextWidth(status.c_str(), TextStyle::SMALL);
      tr.RenderText(status.c_str(), 440 - statusW, y + 6,
                    p->Busy() ? kOrange : kGray, TextStyle::SMALL);
    }
    std::string name = Fit(tr, p->Name(), 440 - 34 - statusW - 12,
                           TextStyle::NORMAL, FACE_BOLD);
    tr.RenderText(name.c_str(), 34, y + 2, kWhite, TextStyle::NORMAL, 0.0f,
                  FACE_BOLD);
    std::string desc = Fit(tr, p->Description(), 440 - 34, TextStyle::SMALL);
    tr.RenderText(desc.c_str(), 34, y + 22, kGray, TextStyle::SMALL);
  }

  Fill(r, 0, kFooterY, 480, 272 - kFooterY, 255, 255, 255, 20);
  char line[48];
  snprintf(line, sizeof line, "%d plugin%s switched on", n,
           n == 1 ? "" : "s");
  tr.RenderText(line, 40, kFooterY + 2, kGray, TextStyle::SMALL);
  int x = 40, y = kFooterY + 19;
  if (n > 0)
    x = DrawPadHint(r, tr, PAD_CROSS, "Open", x, y);
  DrawPadHint(r, tr, PAD_CIRCLE, "Back", x, y);
}
