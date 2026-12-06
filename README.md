<p align="center"><img src="assets/logo.png" alt="PSPReader logo: a bookshelf of colorful books with the PSPReader wordmark" width="480"></p>

# PSPReader

**An EPUB reader for the Sony PSP that feels like Apple Books or Kindle.**

PSPReader turns a PSP into a calm, pocket-sized e-reader:
- It remembers your place in every book and shows how far through you are.
- Pages are set like a printed book, with real bold and italic type, justified text and hyphenation.
- It runs comfortably within the PSP's 32 MB of RAM and its battery.

<table>
  <tr>
    <td><img src="docs/screenshots/library.png" alt="Library with book covers, progress bars and '2% read' under the selected book" width="400"></td>
    <td><img src="docs/screenshots/reading.png" alt="A page of Alice in Wonderland in PT Serif, justified, with pages left in chapter and percent read in the footer" width="400"></td>
  </tr>
  <tr>
    <td align="center">Your library, most recently read first</td>
    <td align="center">Justified, hyphenated pages with progress in the footer</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/formatting.png" alt="Bold, italic, underlined, bold italic and struck-out words rendered in PT Serif" width="400"></td>
    <td><img src="docs/screenshots/night.png" alt="The same page in the Night theme: light text on near-black" width="400"></td>
  </tr>
  <tr>
    <td align="center">Real bold, italic and underline</td>
    <td align="center">Night theme (also Sepia, Light and Gray)</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/contents.png" alt="Contents panel listing chapters with the percentage where each begins" width="400"></td>
    <td><img src="docs/screenshots/settings.png" alt="Reading Settings: theme, font, text size, margins, line spacing, justify, hyphenation, paragraphs, progress footer, clock and battery" width="400"></td>
  </tr>
  <tr>
    <td align="center">Contents and bookmarks, one button away</td>
    <td align="center">Reading settings</td>
  </tr>
</table>

## What it does

### Picks up where you left off
- **Every book keeps its own place.** Open any book and you land on the page you were reading, with a small "Resumed where you left off" note.
- **Saving is automatic.** Your place is saved a couple of seconds after you stop turning pages and whenever you leave the book. If the battery dies mid-chapter, you lose at most a page turn or two.
- **Reflowing keeps your spot.** Change the text size, font, margins or screen rotation and you stay on the same word.

### Shows how far you are
- **The page footer** shows *pages left in this chapter*, your percentage through the book and a thin progress bar. You can hide it.
- **The library** has a progress bar under each cover. The selected book says "37% read", "New" or "Finished", and the books you're reading come first.
- **The contents list** shows where each chapter starts, so you can see how long chapters are.

### Sets pages like a real book
- **Bold, italic, bold italic, underline and strikethrough** in their real typefaces. They come from the book's tags (`<b>`, `<i>`, `<em>`, `<u>`, `<s>`, ...), inline CSS and common class names.
- **Two bundled typefaces**: PT Serif, the default, and Inter.
- **You can add your own fonts** (see [Using your own fonts](#using-your-own-fonts)).
- **Justified or ragged-right text**, with first-line indents or spaced paragraphs, as you prefer.
- **Hyphenation** in English, German, French, Spanish, Italian, Portuguese and Russian, chosen from the book's language.
- **Headings, block quotes, lists and scene breaks** with proper spacing. Curly quotes and punctuation stay attached to their words, and HTML entities display correctly.

### Makes it yours
- **Four themes**: Sepia, Light, Gray and Night.
- **Text size**, margins, line spacing, justification, hyphenation and paragraph style, all in one Settings menu.
- **Bookmarks**: press Square to mark a page. The Bookmarks tab lists each one with a text snippet and where it is in the book.
- **Vertical (TATE) mode**: rotate the PSP for a tall, phone-like page.

### Built for the PSP
- The CPU drops to 66 MHz while you read and speeds up only when you press a button, to save battery.
- Chapters are laid out in the background, so the first page appears straight away.
- Cover art is decoded in memory and scaled to fit the PSP's texture limits.
- Chinese, Japanese and Korean books switch to a bundled CJK font automatically.

## Install

1. Download `PSPReader-v2.0.0.zip` from the [Releases page](https://github.com/Wheels56/PSPReader/releases), or [build it yourself](#building).
2. Copy the `PSPReader` folder to `PSP/GAME/` on your Memory Stick. It contains `EBOOT.PBP` plus the `fonts/`, `hyph/` and `assets/` folders.
3. Put your `.epub` files in `PSP/GAME/PSPReader/books/`.
4. Start **PSPReader** from the Game menu.

**Coming from PSP-BookReader 1.x?** Move `books/`, `config.bin` and `progress.bin` from `PSP/GAME/PSP-BookReader` to `PSP/GAME/PSPReader`. Your settings and reading position carry over on first launch.

## Controls

**In the library**

| Button | Action |
| :--- | :--- |
| Left / Right | Choose a book |
| L / R | Jump four books |
| Cross | Open the book where you left off |
| Select | Settings |
| Start | Quit |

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

## Building

You need the [PSPDEV](https://pspdev.github.io/) toolchain with SDL2, SDL2_ttf and SDL2_image installed (`psp-pacman`). pugixml and miniz are vendored in `lib/`.

```sh
make                      # builds EBOOT.PBP
wsl -- bash build.sh      # the same, from Windows via WSL
make host-test            # unit tests + 20,000-run fuzz pass (no PSP SDK needed)
python tools/make_logo.py # redraws assets/logo.png, ICON0.PNG and PIC1.PNG
```

To make a release, copy `EBOOT.PBP` together with the `fonts/`, `hyph/` and `assets/` folders into a `PSPReader/` folder.

The host tests build the HTML extractor, layout helpers, hyphenator and font catalog under AddressSanitizer and UBSan.

## Under the hood

- **Layout.**
  - Chapters are parsed into styled words and broken into lines with justification and Liang hyphenation, a few hundred words per frame.
  - Positions are stored as word indices, which is why any reflow returns you to the same word.
- **Fonts.**
  - Each size and style (regular, bold, italic, bold italic) is opened only the first time it's drawn.
  - Rendered words go into an LRU texture cache. Measurements go into an FNV-1a–hashed metrics cache, so laying out a page is mostly arithmetic.
- **Memory.**
  - Covers over 2 MB are skipped.
  - Covers larger than the GPU's 512×512 texture limit are resampled.
  - EPUB data is decompressed straight to memory with miniz and read from memory with `SDL_RWFromMem`.
- **Storage.**
  - `config.bin` has a magic number and a size header, so new settings can be added without breaking older files.
  - Progress is written once per reading pause, not on every page turn, to spare the Memory Stick.
- **Power.**
  - The CPU runs at 66 MHz when idle, 222 MHz while you're using the menus and 333 MHz while scanning the library.
  - The main loop slows its polling when nothing is happening.
- **TATE mode.** Rotation is handled with logical coordinates and a remapped D-pad, so every screen works sideways.

## Licenses

| Asset | License |
| :--- | :--- |
| `fonts/PTSerif-*.ttf` (ParaType) | SIL Open Font License 1.1, see `fonts/PTSerif-OFL.txt` |
| `fonts/Inter-*.ttf` (Rasmus Andersson) | SIL Open Font License 1.1, see `fonts/Inter-OFL.txt` |
| `fonts/DroidSansFallback.ttf` | Apache License 2.0 |
| `hyph/*.pat` (hyph-utf8 / TeX hyphenation patterns) | Per-language licenses, see `hyph/LICENSES.txt` |

Contributions are welcome via pull requests.

## Credits

PSPReader is a fork of **[PSP-BookReader by sabraman](https://github.com/sabraman/psp-book-reader)**. The EPUB parsing, library and cover handling, CJK support, TATE mode and power management all come from that project. Thank you!

The bundled fonts are PT Serif by ParaType and Inter by Rasmus Andersson. Hyphenation patterns come from the [hyph-utf8](https://github.com/hyphenation/tex-hyphen) project.
