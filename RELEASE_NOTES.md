# Release v2.0.0: The "Real Reader" Update 📖

This release makes PSPReader feel like Apple Books or Kindle. Every book remembers its place, progress is shown everywhere, and pages are set with real typography.

## Install

1. Download `PSPReader-v2.0.0.zip` from the release assets.
2. Copy the included `PSPReader` folder to `PSP/GAME/` on your Memory Stick.
3. Keep the bundled `fonts/`, `hyph/` and `assets/` directories next to `EBOOT.PBP`.
4. Put your `.epub` files in `PSP/GAME/PSPReader/books/`.

**Upgrading from 1.x:** the app is now called **PSPReader** and installs to `PSP/GAME/PSPReader` instead of `PSP/GAME/PSP-BookReader`. To keep your library and place, move `books/`, `config.bin` and `progress.bin` from the old folder into the new one, then delete the old folder. Your settings and last reading position are migrated automatically on first launch.

## 🏷 New name, new look
- PSP-BookReader is now **PSPReader**. The second P of "PSP" doubles as the R of "Reader".
- New XMB icon and background: a wooden bookshelf of colorful books with the PSPReader wordmark.
- The logo also appears on the library loading screen.

## 🚀 Changes

### 📍 Your place, in every book
- Each book keeps its own position. It is saved a moment after you stop turning pages and whenever you leave the book.
- Opening a book resumes on the exact page, with a "Resumed where you left off" toast. New books open on their cover.
- Changing text size, font, margins, spacing or rotation keeps you on the same word.
- The library is sorted by most recently read.

### 📊 Completion percentage
- The reader footer shows pages left in the chapter, the book percentage and a progress bar. It can be turned off in Settings.
- Covers in the library show a progress bar, and the selected book shows "N% read", "New" or "Finished".
- The Contents list shows where each chapter starts as a percentage and highlights the current chapter.

### 🔖 Bookmarks
- **Square** adds or removes a bookmark on the current page, shown as a ribbon in the corner.
- **Triangle** opens a Contents / Bookmarks panel. Bookmarks show their percentage and a text snippet. Press **Square** in the list to delete one.

### ✍️ Formatting
- **Bold, italic, bold italic, underline and strikethrough** come from tags, inline CSS and common class names.
- True style faces are bundled: **PT Serif**, the new default book face, and **Inter**, with Regular, Bold, Italic and Bold Italic for each. Choose Serif or Sans in Settings.
- Justified text with first-line indents, or spaced paragraphs.
- Hyphenation for English, German, French, Spanish, Italian, Portuguese and Russian, picked from the book's language.
- Headings with real spacing, centered lines, indented block quotes, bullet and numbered lists, and scene breaks.
- Punctuation and curly quotes no longer detach from styled words.
- HTML entities (`&eacute;`, `&#8212;`, ...) are decoded, and soft hyphens are respected.
- A new **Gray** theme. Sepia is now the default, and Night is softer.
- Line spacing has three presets.
- EPUB 3 `nav.xhtml` tables of contents are supported, and NCX links resolve relative paths correctly.

### 🔤 Your own fonts
- Drop any `.ttf` or `.otf` font into `fonts/custom/`. It appears in **Settings → Font** after Serif and Sans.
- Name the files `Family-Regular`, `-Bold`, `-Italic` and `-BoldItalic` for real bold and italic. A single file also works, and variable fonts are supported.
- Instructions ship in `fonts/custom/README.txt`.

### 🎮 Controls
- Right/R turns to the next page and Left/L to the previous one. Up/Down changes text size.
- The Settings menu now has 11 options: Theme, Font, Text Size, Margins, Line Spacing, Justify, Hyphenation, Paragraphs, Progress Footer, Clock & Battery and Back to Library.

### 🛠 Under the hood
- Settings use a versioned `config.bin`. Progress (`progress.dat`) and bookmarks (`bookmarks.dat`) are plain text.
- Host tests now cover style flags, entities, lists and hyphenation (110 checks plus a fuzz pass under ASan/UBSan).
