# PSP-BookReader

Turn a Sony PSP into a dedicated EPUB reader.

PSP-BookReader is a C++/SDL2 homebrew app for reading EPUB books on real PSP hardware, with cover art, persistent progress, theme controls, TATE rotation, and careful optimization for the PSP's memory and battery limits.

![PSP-BookReader Library View](thumbnail.png)

## Features

### Reading like Apple Books / Kindle (new in 2.0)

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

### Platform

-   **Interface**: Library view with cover art and an optional clock and battery header.
-   **Orientation**: Vertical (TATE) mode for a 9:16 reading aspect ratio.
-   **Library Management**: Metadata extraction and persistent caching for library indexing.
-   **Resource Efficiency**: LRU texture caching, lazily loaded font faces and incremental background layout.
-   **Wide Character Support**: Conditional font switching for CJK (Chinese, Japanese, Korean) and Latin/Cyrillic scripts.
-   **Power Management**: Dynamic frequency scaling and inactivity-based frame throttling.

## Why It Stands Out

-   **Built for real PSP constraints**: Designed around 32MB RAM limits, texture caps, and Memory Stick I/O bottlenecks.
-   **Actually pleasant to read on**: Themes, font scaling, margin controls, chapter navigation, and progress persistence make it feel like a reader instead of a tech demo.
-   **Hardware-aware battery savings**: Dynamic CPU scaling and idle throttling reduce power draw during long reading sessions.
-   **Unusual but useful device reuse**: It gives old PSP hardware a calm, practical second life as a pocket ebook reader.

## Quick Start

1.  Download the latest packaged release from the [GitHub Releases page](https://github.com/Wheels56/psp-book-reader/releases/latest), or build it yourself with the PSP toolchain.
2.  Copy the `PSP-BookReader` folder (containing `EBOOT.PBP`, `fonts/` and `hyph/`) to `PSP/GAME/` on your Memory Stick.
3.  Put your `.epub` files in `PSP/GAME/PSP-BookReader/books/`.
4.  Launch the app from the PSP Game menu.

Upgrading from 1.x: your settings and last position are migrated automatically.

## Controls

### Library

| Button | Action |
| :--- | :--- |
| **D-Pad Left/Right** | Choose a book |
| **L / R** | Jump a page of books |
| **Cross (X)** | Open the book (resumes where you left off) |
| **Select** | Settings |
| **Start** | Exit |

### Reader

| Button | Action |
| :--- | :--- |
| **Right / R** | Next page |
| **Left / L** | Previous page |
| **Up / Down** | Larger / smaller text |
| **Square** | Add or remove a bookmark on this page |
| **Triangle** | Contents & Bookmarks (Left/Right switches tab, X goes there, Square deletes a bookmark) |
| **Circle (O)** | Rotate screen (TATE mode) |
| **Select** | Settings: theme, font, text size, margins, line spacing, justify, hyphenation, paragraph style, progress footer, clock & battery |
| **Start** | Back to the library (progress is saved) |

## Saved Files

All files live next to `EBOOT.PBP`, except `library.cache`, which is in `books/`:

| File | Contents |
| :--- | :--- |
| `config.bin` | Settings (versioned; older files are read and upgraded) |
| `progress.dat` | One line per book: path, chapter, word, percent, last-opened order (plain text) |
| `bookmarks.dat` | One line per bookmark: path, chapter, word, percent, snippet (plain text) |
| `library.cache` | Cached book metadata |

## Build Instructions

### Dependencies

The project requires the following libraries in the PSP toolchain:

-   **SDL2**: System abstraction and rendering.
-   **SDL2_ttf**: FreeType-based font rendering.
-   **SDL2_image**: Image decoding (PNG/JPG).
-   **pugixml**: XML parsing for metadata and navigation.
-   **miniz**: ZIP extraction for EPUB data.

### Building

1.  Configure the **PSPdev** toolchain.
2.  Install dependencies via the toolchain package manager (e.g., `psp-pacman`).
3.  Execute `make` in the repository root (on Windows: `wsl -- bash build.sh`).

The resulting `EBOOT.PBP` will be located in the root directory. Ship it together with the `fonts/` and `hyph/` folders.

### Tests

`make host-test` (or `tests/run_host_test.sh`) builds the HTML extractor, layout helpers and hyphenator for the host with AddressSanitizer/UBSan. It then runs the unit tests and a 20,000-iteration fuzz pass. No PSP SDK is needed.

## Fonts & Licenses

| Asset | License |
| :--- | :--- |
| `fonts/PTSerif-*.ttf` (ParaType) | SIL Open Font License 1.1, see `fonts/PTSerif-OFL.txt` |
| `fonts/Inter-*.ttf` (Rasmus Andersson) | SIL Open Font License 1.1, see `fonts/Inter-OFL.txt` |
| `fonts/DroidSansFallback.ttf` | Apache License 2.0 |
| `hyph/*.pat` (from hyph-utf8 / TeX hyphenation patterns) | Per-language licenses, reproduced in `hyph/LICENSES.txt` |

If a style face is missing, the renderer falls back to synthetic bold or italic, so a minimal install with only `Inter-Regular.ttf` still works.

## Technical Implementation Details ("Development Hacks")

Developing a modern reader for hardware with 32MB of RAM required several specific architectural optimizations and workarounds.

### 1. Dynamic Power Management (DFS)
To maximize battery life, the application implements event-driven frequency scaling:
-   **Automated Scaling**: The CPU drops to **66MHz** after 2 seconds of inactivity, scaling back to **222MHz** for UI interaction and **333MHz** for intensive tasks like library scanning.
-   **Frame Throttling**: The main loop reduces poll frequency when idle, significantly lowering CPU utilization during passive reading.

### 2. The CJK Tokenizer Hack
Without a heavy dictionary-based tokenizer, supporting CJK line-breaking is difficult.
-   **Byte-Level Detection**: The extractor identifies 3-byte UTF-8 sequences (typical for CJK ideographs) and treats each as a standalone "word."
-   **Arithmetic Wrapping**: This allows the standard whitespace-based layout engine to wrap CJK text correctly without dedicated script-aware logic.

### 3. Adaptive Incremental Layout
To prevent UI stutter upon loading large book chapters, we avoid blocking the main thread.
-   **Frame Throttling**: The layout engine processes 500 words per frame. This budget is dynamically doubled if the user is actively waiting (e.g., pressing "Next Page").
-   **Position Anchors**: Reading positions are tracked via word indices. When the user changes font size or rotates the screen, the engine reflows the text and instantly scrolls to maintain the exact word position.

### 4. Hardware-Specific Memory Guards
On the PSP-1000, 32MB of RAM is extremely restrictive.
-   **Cover Guard**: Uncompressed images are limited to 2MB. Larger covers are rejected to prevent OOM (Out of Memory) crashes.
-   **GE Texture Limit**: The PSP Graphics Engine has a 512x512 texture size limit. The app detects oversized covers and re-samples them locally to stay within hardware bounds.

### 5. Disk I/O & Serialization Hacks
-   **RWops Buffering**: Data is decompressed via `miniz` directly to memory and fed to SDL via `SDL_RWFromMem`. This bypasses the slow Memory Stick I/O for all image decoding.
-   **Lightweight Persistence**: Settings are a raw struct dump (`config.bin`) behind a magic and size header, so new fields can be appended without breaking older files. Per-book progress and bookmarks are small tab-separated text files, written at most once per reading pause rather than on every page turn, to spare the Memory Stick.
-   **Metadata Caching**: A `library.cache` file stores book info, avoiding expensive ZIP/XML parsing on every launch.

### 6. Optimized Font Pipeline
-   **Dual-Tier Caching**: Uses a combined hardware texture cache and a theoretical metrics cache (FNV-1a hashed) to make layout an O(N) arithmetic task.
-   **Zero-Check Font Switching**: Detects book language from OPF metadata and locks the renderer to a specific font (Droid Sans Fallback vs PT Serif/Inter) to avoid per-character Unicode checks during the render loop.
-   **Lazy Style Faces**: Each size/face pair (regular, bold, italic, bold italic) is opened only when first drawn. Layout measures and draws word by word, so styles can change mid-line.

### 7. TATE Coordinate Engine
-   **Input Remapping**: While `SDL_RenderCopyEx` handles the visual 90-degree rotation, the input handler uses a specialized remap matrix for the D-Pad and Analog axes to keep navigation intuitive.
-   **Event Latching**: Atomic state transitions in the input handler prevent "double-triggering" across multiple logical states in a single frame.

## Contribution

Technical contributions are welcome via Pull Requests.

## Credits

Forked from [sabraman/psp-book-reader](https://github.com/sabraman/psp-book-reader).

## License

This project is open source. Bundled fonts and hyphenation patterns keep their own licenses (see above).
