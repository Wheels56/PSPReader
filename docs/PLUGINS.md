# PSPReader plugins

Plugins add features that reach outside the PSP. Each one brings books in from a library somewhere else and keeps your place in sync with it. Two plugins ship with PSPReader:

| Plugin | Folder | What it does |
| --- | --- | --- |
| Zotero | `plugins/zotero/` | EPUBs from your Zotero library (zotero.org), with your place shared with Zotero's reader |
| Calibre | `plugins/calibre/` | EPUBs from a calibre library on your computer, with your place shared with calibre's browser viewer |

Plugins come in the **PSPReader+Plugins** package. The plain **PSPReader** package has none: it never uses Wi-Fi, has a smaller EBOOT and leaves more memory for books.

## Using plugins

Press **Triangle** on the library shelf to open **Plugins**. It lists every plugin that is switched on, with what it does and how it is doing: "Set up needed", "Updating…", "Downloading 40%", "12 books" and so on.

| Button | On the Plugins list |
| --- | --- |
| Up / Down | Choose a plugin |
| Cross | Open its menu |
| Circle, Triangle or Start | Back to the shelf |

Zotero and Calibre have the same kind of menu: the EPUBs in that library.

| Button | In a library plugin's menu |
| --- | --- |
| Up / Down, Left / Right | Move by one book, or by a screen |
| L / R | Show one collection (Zotero) or tag (Calibre) at a time |
| Cross | Download the book, or read it if it is already on the PSP |
| Square | Cancel a download, or (pressed twice) remove the book from the PSP |
| Triangle | Check the library for changes |
| Circle | Back to the Plugins list |

Downloads keep going while you read. The library header shows their progress, and each finished book appears on the shelf.

When you leave a book from a plugin, PSPReader sends your place back in the background and shows "Place saved to Zotero" (or Calibre). If you read further on your computer, the book opens there next time, with a "Moved to your place from …" note.

Wi-Fi is switched on only while a plugin needs it, and off again once nothing does. The PSP's Wi-Fi switch must be on.

## Installing a plugin

A plugin is switched on by its folder. Make the folder under `PSP/GAME/PSPReader/plugins/` and put its `settings.txt` in it:

```
PSP/GAME/PSPReader/
  EBOOT.PBP
  plugins/
    cacert.pem            certificates for secure (https) connections
    zotero/
      settings.txt        your Zotero key
    calibre/
      settings.txt        your calibre server
```

To switch a plugin off, delete or rename its folder. The PSPReader+Plugins package has a ready-made folder for each plugin, with a `settings.txt.example` to copy.

Settings files are plain text, one `name = value` per line. Lines starting with `#` are comments. Each plugin also keeps its own files (lists for offline use, reading positions) in its folder.

All plugins use one of the Wi-Fi connections saved in the PSP's **Settings > Network Settings**. `wifi = 2` in a settings file picks the second one; the default is the first.

### Zotero

1. Sign in at [zotero.org/settings/keys](https://www.zotero.org/settings/keys) and create a private key. Tick "Allow library access". To send your reading position back to Zotero, also tick "Allow write access"; PSPReader only ever writes reading positions with it.
2. Copy `plugins/zotero/settings.txt.example` to `plugins/zotero/settings.txt` and fill in:

   ```
   key = your API key
   user = your userID ("Your userID for use in API calls" on that page)
   ```

Only EPUB files in Zotero storage can be downloaded. Linked files on your computer are not uploaded to zotero.org, and a book shows "Not synced" until Zotero has uploaded it. Zotero on your computer only sees a new reading position after it syncs.

**Upgrading from PSPReader 2.2:** you don't need to do anything. The first time it starts, PSPReader moves `zotero.txt`, its cache files and `cacert.pem` into `plugins/`.

### Calibre

The Calibre plugin talks to calibre's **Content server**, the same one that lets you read your library in a web browser.

1. In calibre, click **Connect/share > Start Content server**. To keep it running, go to **Preferences > Sharing over the net** and tick "Run server automatically when calibre starts".
2. Note your computer's address on your home network, for example `192.168.1.20`. **Connect/share** shows it, along with the port (8080 by default).
3. Copy `plugins/calibre/settings.txt.example` to `plugins/calibre/settings.txt` and fill in:

   ```
   server = 192.168.1.20:8080
   # Only if the server has more than one library:
   library = Calibre Library
   # Only if you turned on "Require username and password":
   username = reader
   password = secret
   ```

`server` can also be a full address such as `https://books.example.org/calibre`. For https, `plugins/cacert.pem` must hold the certificate's root (a self-signed certificate will not work).

Every book in the library that has an EPUB format is listed, sorted by title. L/R filters by tag. Books download as `books/calibre-<id>.epub`.

**Reading position sync** works with calibre's own **browser viewer**: the reader you get by opening a book from the Content server in a web browser, not calibre's E-book viewer app, which keeps its positions to itself. PSPReader saves its place under the device name "PSPReader". It takes another device's place when that place is newer than the last one PSPReader saw or sent. Places are EPUB CFIs, with the fraction of the book as a fallback.

If the server asks for a login, PSPReader uses digest or basic authentication, whichever the server wants. On your home network the connection is plain http, as it is for the browser.

## Writing a plugin

Plugins are C++ classes built into the EBOOT. There is no loading of code at run time; a plugin's folder only switches it on. To add one:

1. **Write the class.** Make a file in `src/plugins/` with a class that derives from `Plugin` (`include/plugin.h`). If it brings books in from a library elsewhere, derive from `RemoteLibraryPlugin` instead: the list screen, downloads progress, L/R filters and "Place saved" toasts then come for free, and you fill in the `RemoteLibrary` calls (`include/remote_library.h`).
2. **Give it a maker.** End the file with a function that returns a new instance, and declare it in `include/plugin_registry.h`:

   ```cpp
   Plugin *NewExamplePlugin() { return new ExamplePlugin(); }
   ```

3. **Register it** in `Plugins::BuiltIn()` (`src/plugins/plugins.cpp`). The order there is the order of the list.
4. **Build it.** Add its object file to `OBJS` in the `Makefile`, and to the `filter-out` list for `PLUGINS=0` if it uses the network.
5. **Document it** in this file, with an example settings file, and add its folder to `tools/package_release.py`.

### The Plugin interface

| Call | When | What to do |
| --- | --- | --- |
| `Id()` | always | The folder name: lower case, no spaces (`"example"`) |
| `Name()`, `Description()` | Plugins list | Its name, and one short line on what it does |
| `WantsNetwork(dir)` | first thing at start | Return true if your settings say Wi-Fi will be needed. The network modules are then loaded early, while memory is free. |
| `Start(dir)` | once, after SDL starts | Read `dir + "/settings.txt"` and start your background thread. Nothing slow here. |
| `Stop(timeoutMs)` | at exit | End your thread. Return false if it would not stop in time. |
| `StatusLine()`, `Busy()` | every frame on the list | A few words on how it is doing; whether it is doing network work (the CPU then runs at 333 MHz) |
| `FilesSerial()` | every frame | A number to bump when you add or delete a file in `books/`: the shelf is scanned again |
| `DownloadPercent()` | every frame | 0–99 while downloading, for the library header; otherwise -1 |
| `TakeToast()` | every frame | A short message to show once on the shelf, or "" |
| `Enter()`, `Leave()` | your menu opens / closes | Set up or let go of anything the screen needs |
| `Update(input)` | every frame in your menu | Read buttons. Return `PluginAction::BACK` to go back, or `OPEN` with a path to read a book. |
| `Render(sdl, text, frame)` | every frame in your menu | Draw the whole 480×272 screen. `DrawShelfBackdrop`, `DrawPadButton` and `DrawPadHint` (`include/library_screen.h`) match the rest of the app. |
| `OwnsBook(path)` | opening or leaving a book | Whether the book file is one of yours (by its name, such as `books/example-12.epub`) |
| `TakePlace(path)` | opening one of your books | A place read further elsewhere (`BookPlace`), or an empty one |
| `SavePlace(path, place)` | leaving one of your books | Remember the place and send it in the background |
| `HasPlacesToSend()`, `FinishSending(ms)` | quitting inside a book | Whether a place is still unsent; then wait for it to be sent (the app shows "Saving your place to …") |

`BookPlace` holds an EPUB CFI in PSPReader's form (`/6/16!/4/2/1:0`, see `include/epub_cfi.h`) and the fraction of the book (0–1). Fill in either or both.

### Rules for plugins

- **Never block the main loop.** Every call above runs on the main thread, once a frame. Do network and file work on your own thread (`SDL_CreateThreadWithStackSize`, with 256 KB of stack if you use https), and guard shared state with a mutex. The status a screen shows should be a copy taken under the lock.
- **Share Wi-Fi.** Join with `Net::Connect(profile, timeoutMs, err, yourClientBit)` and release with `Net::Disconnect(yourClientBit)`. Add a client bit for your plugin in `include/net.h`. Wi-Fi stays on while any plugin holds it. Release it once your queue is empty and your menu is closed, to save battery.
- **Use `Http`** (`include/net.h`) for requests: https certificate checks, reused connections, redirects, downloads that land only when they are complete, and logins (`include/net_login.h`). Header values go only to the host you asked for, never to a redirect target.
- **Keep files in your folder** (`plugins/<id>/`), except the books in `books/`. Name books `books/<id>-<something>.epub` so `OwnsBook` can recognise them.
- **Keep secrets out of the log.** `DebugLogger::Log` writes to `debug.log` when `debug.txt` exists. Never log keys, passwords or full URLs with credentials in them.
- **Watch memory.** The PSP leaves about 4 MB outside the app's heap for threads and the network. Read replies with a size limit, and stream large files to the Memory Stick.
- **Test what can be tested on a computer.** Put parsing and URL building in pure functions (as `src/calibre/calibre_api.cpp` does) and add cases to `tests/host_test.cpp`; `make host-test` runs them with address and undefined-behaviour checks.

### Building without plugins

`make PLUGINS=0` builds PSPReader with no plugins: `Plugins::BuiltIn()` is empty, the shelf shows no Triangle, and curl, Mbed TLS and the PSP network libraries are left out. Run `make clean` when switching between the two builds.
