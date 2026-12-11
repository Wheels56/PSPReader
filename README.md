<p align="center"><img src="assets/logo.png" alt="PSPReader logo: a bookshelf of colorful books with the PSPReader wordmark" width="480"></p>

# PSPReader

Turn a Sony PSP into a dedicated EPUB reader. *(Formerly PSP-BookReader.)*

PSPReader is a C++/SDL2 homebrew app for reading EPUB books on real PSP hardware, with cover art, persistent progress, theme controls, TATE rotation, and careful optimization for the PSP's memory and battery limits.

## Features

### Reading like Apple Books / Kindle

-   **Remembers your place in every book**: Each book keeps its own position (`progress.dat`), saved a couple of seconds after you stop turning pages and whenever you leave the book. Reopening a book drops you back on the same page with a "Resumed where you left off" toast. Changing the font, text size, margins or rotation keeps you on the same word.
-   **Completion percentage everywhere**:
    -   The reader footer shows how many pages are left in the chapter, the book percentage and a thin progress bar.
    -   Each cover in the library has a progress bar, and the selected book shows "37% read", "New" or "Finished".
    -   The library is sorted by most recently read.
-   **Bookmarks**: Square toggles a bookmark on the current page, shown as a ribbon in the corner. Bookmarks are listed with their percentage and a text snippet.
-   **Contents & Bookmarks panel**: Triangle opens a two-tab panel. The chapter list shows where each chapter starts as a percentage and marks the current chapter. EPUB 3 `nav.xhtml` tables of contents are supported in addition to NCX.
-   **Rich text styles**:
    -   **Bold**, *italic*, ***bold italic***, underline and ~~strikethrough~~ come from `<b>`/`<strong>`, `<i>`/`<em>`/`<cite>`, `<u>`/`<ins>`, `<s>`/`<del>`, inline `style="font-weight/font-style/text-decoration"`, and common class names.
    -   True font faces are used where available (no fake slanting).
-   **Book-quality typography**:
    -   Two typefaces: PT Serif, the default for body text, and Inter (sans).
    -   Justified text with first-line paragraph indents, or spaced paragraphs.
    -   Hyphenation (Liang/TeX patterns) for English, German, French, Spanish, Italian, Portuguese and Russian, chosen from the book's language.
    -   Headings with proper spacing, centered text, indented block quotes, bulleted and numbered lists, and scene breaks for `<hr>`.
    -   HTML entities are decoded, curly quotes, punctuation and styled words stay glued together, and soft hyphens and zero-width spaces are handled.
-   **Four themes**: Sepia (default), Light, Gray and Night, each with tuned text, secondary and accent colors.

### Your Zotero library over Wi-Fi

Zotero support comes in the **PSPReader+Zotero** package. The plain **PSPReader** package leaves it out: no Wi-Fi code at all, a smaller EBOOT and more memory for books.

-   **Download books like a Kindle**: Triangle on the shelf opens your Zotero library: every EPUB in My Library, with title, author, year and size. Pick one and press Cross to download just that book. It appears on the shelf as soon as it is done.
-   **Keeps going in the background**: downloads queue up and continue while you read. Progress shows on the Zotero screen and in the library header, and Square cancels.
-   **Collections**: L and R show one Zotero collection at a time.
-   **Safe with big files**: books stream straight to the Memory Stick, are checked against Zotero's MD5 and are kept only when complete. PSPReader checks for free space first.
-   **Works offline too**: the list is cached, so it shows at once, and Wi-Fi is switched off again when nothing needs it.
-   **Removing a download** (Square, twice) frees the space on the PSP and leaves the book in Zotero.
-   **Scanned books are spotted before you download them**: EPUBs that are only page images (with next to no text in Zotero's index) are greyed out, and Cross says "Incompatible EPUB Format".
-   **Your place follows you**: a book from Zotero opens where you last read it in Zotero's reader, with a "Moved to your place from Zotero" note. When you leave a book, PSPReader sends its page back in the background, so Zotero on your computer opens there too. Positions are EPUB CFIs, the format Zotero uses, matched to the first word on the page.

See [Connecting Zotero](#connecting-zotero) to set it up.

### Platform

-   **Interface**: Library view with cover art and an optional clock and battery header.
-   **Orientation**: Vertical (TATE) mode for a 9:16 reading aspect ratio.
-   **Library Management**: Metadata extraction and persistent caching for library indexing.
-   **Resource Efficiency**: LRU texture caching, lazily loaded font faces and incremental background layout.
-   **Many scripts**: Hebrew (drawn right to left, with vowel points), polytonic Greek, extended Latin for transliteration (ḥ, ṣ, ā), Fraktur sigla (𝔊, 𝔖) and CJK. Each character missing from the reading font is drawn with a bundled Noto or Droid font, on the same baseline.
-   **Power Management**: Dynamic frequency scaling and inactivity-based frame throttling.

## Why It Stands Out

-   **Built for real PSP constraints**: Designed around 32MB RAM limits, texture caps, and Memory Stick I/O bottlenecks.
-   **Actually pleasant to read on**: Themes, font scaling, margin controls, chapter navigation, and progress persistence make it feel like a reader instead of a tech demo.
-   **Hardware-aware battery savings**: Dynamic CPU scaling and idle throttling reduce power draw during long reading sessions.
-   **Unusual but useful device reuse**: It gives old PSP hardware a calm, practical second life as a pocket ebook reader.

## Quick Start

1.  Download the latest release from the [GitHub Releases page](https://github.com/Wheels56/PSPReader/releases/latest), or build it yourself with the PSP toolchain. There are two packages:
    -   `PSPReader-vX.Y.Z.zip`: the reader on its own. It never uses Wi-Fi.
    -   `PSPReader-Zotero-vX.Y.Z.zip`: **PSPReader+Zotero**, the same reader plus downloads and reading-position sync with your Zotero library over Wi-Fi.

    Both install to the same folder and share your books, settings and progress, so you can switch at any time by copying the other package over it.
2.  Copy the `PSPReader` folder (containing `EBOOT.PBP`, `fonts/`, `hyph/` and `assets/`) to `PSP/GAME/` on your Memory Stick.
3.  Put your `.epub` files in `PSP/GAME/PSPReader/books/`.
4.  Launch the app from the PSP Game menu.

Upgrading from 1.x (PSP-BookReader): move `books/`, `config.bin` and `progress.bin` from `PSP/GAME/PSP-BookReader` into `PSP/GAME/PSPReader`. Your settings and last position are migrated automatically on first launch.

## Connecting Zotero

This needs the PSPReader+Zotero package. PSPReader reads your library with a Zotero API key.

1.  On the PSP, set up your Wi-Fi in Settings > Network Settings.
2.  Sign in at [zotero.org/settings/keys](https://www.zotero.org/settings/keys) and create a new private key. Tick "Allow library access". To send your reading position back to Zotero, also tick "Allow write access"; PSPReader only ever writes reading positions with it. Without write access, positions still come from Zotero to the PSP, just not the other way.
3.  Copy `zotero.txt.example` to `PSP/GAME/PSPReader/zotero.txt` and fill in the key and the userID shown on that page ("Your userID for use in API calls").
4.  Make sure `cacert.pem` is next to `EBOOT.PBP` (it is in the release). It holds the certificates PSPReader uses to check it is really talking to Zotero.

Only EPUB files stored in Zotero storage can be downloaded: linked files on your computer are not uploaded to zotero.org, and a book shows "Not synced" until Zotero has uploaded it.

The logo and XMB art (`assets/logo.png`, `ICON0.PNG`, `PIC1.PNG`) are generated by `python tools/make_logo.py`.

## Controls

**In the library**

| Button | Action |
| :--- | :--- |
| Left / Right | Choose a book |
| L / R | Jump four books |
| Cross | Open the book where you left off |
| Triangle | Your Zotero library (when `zotero.txt` is set up) |
| Select | Settings |
| Start | Quit |

**On the Zotero screen**

| Button | Action |
| :--- | :--- |
| Up / Down | Choose a book (Left / Right jump a page) |
| L / R | Show one collection, or all books |
| Cross | Download the book, or read it once it is on the PSP |
| Square | Cancel a download, or remove a downloaded book (press twice) |
| Triangle | Check Zotero for changes |
| Circle | Back to the library |

**While reading**

| Button | Action |
| :--- | :--- |
| Right / R | Next page |
| Left / L | Previous page |
| Up / Down | Bigger / smaller text |
| Square | Bookmark this page (press again to remove it) |
| Triangle | Contents & Bookmarks. Left/Right switches tab, Cross jumps there, Square deletes a bookmark |
| Circle | Rotate the screen (TATE mode) |
| Select | Settings |
| Start | Back to the library (your place is saved) |

## Using your own fonts

<img src="docs/screenshots/custom-font.png" alt="A page set in Lato, a font added to fonts/custom" width="400" align="right">

Any TrueType (`.ttf`) or OpenType (`.otf`) font can be your reading font:

1. Copy the font files to `PSP/GAME/PSPReader/fonts/custom/`.
2. Restart PSPReader.
3. Open **Settings → Font**. Press Left/Right to cycle through Serif, Sans and every family in `fonts/custom/`.

For real bold and italic text, name the files by family and style:

```
Lato-Regular.ttf    Lato-Bold.ttf
Lato-Italic.ttf     Lato-BoldItalic.ttf
```

- Dashes, underscores, spaces and CamelCase all work: `Open_Sans_Bold.ttf`, `Georgia Bold Italic.ttf`, `GeorgiaBold.ttf`.
- `Oblique` counts as italic. `Roman`, `Book` and `Normal` count as regular.
- **One file is enough.** Missing styles are generated from the regular face. Variable fonts such as `Literata[opsz,wght].ttf` show up as "Literata".
- If you delete the font you were using, PSPReader switches back to Serif.
- Menus always use Inter, and CJK books keep the bundled CJK font.
- Smaller font files load faster on the PSP.
- Check that the font's license allows this use. Everything on [Google Fonts](https://fonts.google.com) does.

The same notes ship in `fonts/custom/README.txt`.

<br clear="right">

## Where your data lives

Everything sits next to `EBOOT.PBP`, so it travels with the app folder:

| File | What's in it |
| :--- | :--- |
| `config.bin` | Your settings |
| `progress.dat` | Your place in each book, one line per book (plain text) |
| `bookmarks.dat` | Your bookmarks, one per line with a snippet (plain text) |
| `books/library.cache` | Cached book details, so the library opens fast |
| `zotero.txt` | Your Zotero API key and userID (keep this file private) |
| `zotero_<userID>.cache` | The list of EPUBs in your Zotero library, for offline use |
| `zotero_<userID>.positions` | Reading positions shared with Zotero, and any waiting to be sent |
| `debug.log` | A log for troubleshooting, written only while a file named `debug.txt` is in the PSPReader folder (off by default, to save battery) |
| `books/zotero-<key>.epub` | Books downloaded from Zotero, named by their Zotero attachment key |
| `cacert.pem` | Root certificates for HTTPS (Amazon, Let's Encrypt), built by `tools/make_cacert.py` |

## Building

You need the [PSPDEV](https://pspdev.github.io/) toolchain with SDL2, SDL2_ttf and SDL2_image installed (`psp-pacman`). pugixml and miniz are vendored in `lib/`.

```sh
make                      # builds EBOOT.PBP (PSPReader+Zotero)
make ZOTERO=0             # builds PSPReader without Zotero (make clean between the two)
wsl -- bash build.sh      # the same, from Windows via WSL
make host-test            # unit tests + 20,000-run fuzz pass (no PSP SDK needed)
python tools/make_logo.py # redraws assets/logo.png, ICON0.PNG and PIC1.PNG
```

To make a release, run `tools/build_release.sh` (in WSL), which builds both EBOOTs, then `python tools/package_release.py X.Y.Z`, which writes both zips to `dist/`.

The host tests build the HTML extractor, layout helpers, hyphenator and font catalog under AddressSanitizer and UBSan.

## Under the hood

- **Layout.**
  - Chapters are parsed into styled words and broken into lines with justification and Liang hyphenation, a few hundred words per frame.
  - Positions are stored as word indices, which is why any reflow returns you to the same word.
- **Fonts.**
  - Each size and style (regular, bold, italic, bold italic) is opened only the first time it's drawn.
  - A word is split into runs by the font that has its characters. Hebrew runs are shaped right to left by HarfBuzz, and neighbouring Hebrew words on a line are drawn as one phrase so they read in the right order.
  - Rendered words go into an LRU texture cache. Measurements go into an FNV-1a–hashed metrics cache, so laying out a page is mostly arithmetic.
- **Memory.**
  - Covers over 2 MB are skipped.
  - Covers larger than the GPU's 512×512 texture limit are resampled.
  - EPUB data is decompressed straight to memory with miniz and read from memory with `SDL_RWFromMem`.
- **Storage.**
  - `config.bin` has a magic number and a size header, so new settings can be added without breaking older files.
  - Progress is written once per reading pause, not on every page turn, to spare the Memory Stick.
  - No debug log is written unless you ask for one with `debug.txt`.
- **Power.**
  - The CPU runs at 333 MHz for heavy one-off work (scanning the library, opening a book), 222 MHz while you're pressing buttons, and drops to 66 MHz two seconds after you settle on a page, which is most of your reading time. The speed is chosen after the frame's button presses are read, so the work a press starts never runs at 66 MHz.
  - The CPU runs at 333 MHz while Zotero is working (secure connections are heavy work for the PSP), and Wi-Fi is switched off as soon as nothing needs it. Connections are reused between requests, so the slow part of a secure connection happens about once per session.
  - The main loop slows its polling when nothing is happening.
- **TATE mode.** Rotation is handled with logical coordinates and a remapped D-pad, so every screen works sideways.

## Licenses

| Asset | License |
| :--- | :--- |
| `fonts/PTSerif-*.ttf` (ParaType) | SIL Open Font License 1.1, see `fonts/PTSerif-OFL.txt` |
| `fonts/Inter-*.ttf` (Rasmus Andersson) | SIL Open Font License 1.1, see `fonts/Inter-OFL.txt` |
| `fonts/DroidSansFallback.ttf` | Apache License 2.0 |
| `fonts/NotoSerifExtra-*.ttf`, `fonts/NotoSerifHebrew-*.ttf`, `fonts/NotoSansMath-Fraktur.ttf` (Noto, subset by `tools/make_script_fonts.py`) | SIL Open Font License 1.1, see `fonts/Noto-OFL.txt` |
| `hyph/*.pat` (hyph-utf8 / TeX hyphenation patterns) | Per-language licenses, see `hyph/LICENSES.txt` |
| libcurl (linked into `EBOOT.PBP`) | curl license (MIT/X style) |
| Mbed TLS (linked into `EBOOT.PBP`) | Apache License 2.0 |
| `cacert.pem` (from Mozilla's CA certificate list) | Mozilla Public License 2.0 |

Contributions are welcome via pull requests.

## Credits

PSPReader is a fork of **[PSP-BookReader by sabraman](https://github.com/sabraman/psp-book-reader)**. The EPUB parsing, library and cover handling, CJK support, TATE mode and power management all come from that project. Thank you!

The bundled fonts are PT Serif by ParaType and Inter by Rasmus Andersson. Hyphenation patterns come from the [hyph-utf8](https://github.com/hyphenation/tex-hyphen) project.
