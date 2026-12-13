#pragma once

// The menu of a plugin that brings in books (remote_library.h): the EPUBs
// in a library elsewhere, filtered by collection with L/R. Cross
// downloads a book (or reads one already on the PSP), Square cancels a
// download or removes a downloaded book, Triangle checks for changes,
// Circle goes back. Downloads keep going after the screen is closed.

#include "input_handler.h"
#include "plugin.h"
#include "remote_library.h"
#include "text_renderer.h"
#include <SDL2/SDL.h>
#include <set>
#include <string>
#include <vector>

// PlayStation button symbols, drawn rather than taken from a font, in an
// 11x11 box at (x, y).
enum PadButton { PAD_CROSS, PAD_CIRCLE, PAD_TRIANGLE, PAD_SQUARE };
void DrawPadButton(SDL_Renderer *r, PadButton b, int x, int y);
// A button symbol and its label in the footer; returns the x after it.
int DrawPadHint(SDL_Renderer *r, TextRenderer &tr, PadButton b,
                const char *label, int x, int y);
// The shelf's backdrop: a dark blue gradient over the whole screen.
void DrawShelfBackdrop(SDL_Renderer *r);

class LibraryScreen {
public:
  explicit LibraryScreen(RemoteLibrary &lib) : lib(lib) {}

  void Enter();
  void Leave();
  PluginAction Update(InputHandler &in);
  void Render(SDL_Renderer *r, TextRenderer &tr, uint32_t frame);

private:
  void Sync();
  void Note(const std::string &text, bool error = false);
  const ZoteroBook *Selected() const;

  RemoteLibrary &lib;
  RemoteLib::Status st;
  ZoteroShelf shelf;
  int shelfSerial = -1, filesSerial = -1, messageSerial = -1;
  std::vector<int> visible;       // indices into shelf.books
  std::set<std::string> onPsp;    // keys downloaded to books/
  int filter = -1;                // collection index, -1 for all books
  int sel = 0, scroll = 0;
  std::string confirmKey;         // Square pressed once to remove
  uint32_t confirmUntil = 0;
  std::string incompatibleKey;    // Cross pressed on a page-image EPUB
  uint32_t incompatibleUntil = 0;
  std::string note;
  bool noteError = false;
  uint32_t noteUntil = 0;
};
