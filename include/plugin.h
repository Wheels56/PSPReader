#pragma once

// PSPReader plugins (docs/PLUGINS.md). Plugin code is built into the
// EBOOT; a plugin is switched on by its folder, PSPReader/plugins/<id>/,
// which holds its settings.txt and whatever the plugin keeps. Triangle in
// the library lists the plugins that are switched on; Cross opens one's
// menu, which is its own screen.
//
// A plugin that brings books in (Zotero, Calibre) can also follow them:
// when one of its books is opened it may move the reader to a place read
// further elsewhere, and when the book is left it is told the new place.

#include "remote_library.h"
#include <SDL2/SDL.h>
#include <string>
#include <vector>

class InputHandler;
class TextRenderer;

// A reading position, for plugins that sync them.
struct BookPlace {
  // An EPUB CFI in Zotero's form, "/6/16!/4/2/1:0": spine step, itemref
  // step, then the steps in the chapter (epub_cfi.h). "" when unknown.
  std::string cfi;
  // How far through the whole book (0..1), -1 when unknown. Used when
  // there is no CFI or it does not fit the book.
  double fraction = -1;
  bool Empty() const { return cfi.empty() && fraction < 0; }
};

// What a plugin's screen asks the app to do after a frame.
struct PluginAction {
  enum Kind { NONE, BACK, OPEN };
  Kind kind = NONE;
  std::string path; // OPEN: the book to read
};

class Plugin {
public:
  virtual ~Plugin() {}

  // ---- Who it is -------------------------------------------------------
  // The folder name under plugins/: lower case, no spaces ("zotero").
  virtual const char *Id() const = 0;
  // The name in the Plugins list ("Zotero").
  virtual const char *Name() const = 0;
  // One line under the name: what it does.
  virtual const char *Description() const = 0;

  // ---- Life ------------------------------------------------------------
  // Whether the plugin will need Wi-Fi: the network modules are then
  // loaded at start, while there is memory for them. Reads its settings.
  virtual bool WantsNetwork(const std::string &dir) { return false; }
  // Called once at start with the plugin's folder ("plugins/zotero").
  // Start background work here, not in the constructor.
  virtual void Start(const std::string &dir) = 0;
  // At exit. False if it could not stop within timeoutMs: the app then
  // leaves the network as it is rather than pull it from under a thread.
  virtual bool Stop(int timeoutMs) { return true; }

  // ---- What the Plugins list shows ------------------------------------
  // A short state after the name: "Online", "Set up needed", "3 books".
  virtual std::string StatusLine() { return ""; }
  // Busy with network work: the CPU runs at full speed meanwhile.
  virtual bool Busy() { return false; }
  // Bumps when a book is added to or removed from books/: the shelf is
  // scanned again.
  virtual int FilesSerial() { return 0; }
  // A download's progress (0..100) for the library header, or -1.
  virtual int DownloadPercent() { return -1; }
  // A message for a toast in the library ("Place saved to Zotero"),
  // taken once; "" when there is none.
  virtual std::string TakeToast() { return ""; }

  // ---- Its menu --------------------------------------------------------
  // The plugin's screen, opened with Cross in the Plugins list.
  virtual void Enter() {}
  virtual void Leave() {}
  virtual PluginAction Update(InputHandler &in) = 0;
  virtual void Render(SDL_Renderer *r, TextRenderer &tr, uint32_t frame) = 0;

  // ---- Books it brought in ---------------------------------------------
  // Whether a book in books/ is one of this plugin's (by its file name).
  virtual bool OwnsBook(const std::string &path) { return false; }
  // Opening one of its books: a place read further elsewhere, to move to
  // ("Moved to your place from <Name()>"), or an empty place.
  virtual BookPlace TakePlace(const std::string &path) { return BookPlace(); }
  // Leaving one of its books at `place`. Sending it happens in the
  // background.
  virtual void SavePlace(const std::string &path, const BookPlace &place) {}
  // At exit: whether a place saved is still to be sent (the app then
  // shows "Saving your place to <Name()>..." and calls FinishSending,
  // which waits up to timeoutMs for it).
  virtual bool HasPlacesToSend() { return false; }
  virtual void FinishSending(int timeoutMs) {}
};

// A plugin's menu built on the shared remote library screen
// (library_screen.h): Zotero and Calibre both are one.
class RemoteLibraryPlugin : public Plugin, public RemoteLibrary {
public:
  RemoteLibraryPlugin();
  ~RemoteLibraryPlugin() override;
  const char *Name() const override = 0;
  std::string StatusLine() override;
  bool Busy() override { return GetStatus().Busy(); }
  int FilesSerial() override { return GetStatus().filesSerial; }
  int DownloadPercent() override;
  std::string TakeToast() override;
  void Enter() override;
  void Leave() override;
  PluginAction Update(InputHandler &in) override;
  void Render(SDL_Renderer *r, TextRenderer &tr, uint32_t frame) override;

private:
  class LibraryScreen *screen;
  int seenPositionsSent = -1;
};

namespace Plugins {

// All plugins built into this EBOOT, in the order the list shows them.
const std::vector<Plugin *> &BuiltIn();
// The ones switched on (their folder exists). Valid after Start.
const std::vector<Plugin *> &Enabled();

// Finds the plugins switched on, moves settings from where 2.2 kept them
// and loads the network modules if a plugin wants Wi-Fi. Call first
// thing, while memory is free.
void Init();
// Starts the plugins switched on (their threads). After SDL_Init.
void Start();
// Stops them all; false if one could not stop in time.
bool Stop(int timeoutMs);

// The plugin a book came from, or nullptr.
Plugin *Owner(const std::string &path);

} // namespace Plugins
