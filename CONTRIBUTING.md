# Working on Nova

## The tests

Both run on a modern computer with a C compiler and Python 3; no Mac needed.

    python3 tests/run.py              # books, scripts, imports and exports
    sh tools/layoutcheck/check.sh     # line breaking and Markdown

`tests/run.py` opens and saves sample books with Nova's own code and compares
the result. If a change is meant to alter it, `--accept` stores the new results:
look at what changed before keeping it. The layout check doesn't cover drop
caps, placeholders, footnotes or scripts, so try those on a Mac.

If you fix a bug that changed a file, please add a sample that shows it.
Test on System 7 as well as Mac OS 9: they differ in fonts, menus and memory.

## The code

It is C for the 68K Mac, in `src/`. `nova.h` has the main structures; each file
starts by saying what it does. Some good places to start:

- `buffer.c`: the text, kept in a gap buffer, in Mac Roman
- `markdown.c`: what each paragraph is, and which marks are hidden
- `layout.c`: breaking paragraphs into lines (the busiest code there is)
- `view.c`: drawing the page
- `edit.c`: typing, selecting, undo, find
- `doc.c`, `chapters.c`, `letters.c`: opening and saving, and UTF-8
- `library.c`, `covers.c`: the shelves
- `nova.r`: menus, dialogs and other resources

Things worth knowing:

- An SE/30 is slow. Time anything that runs at each key press on a long book:
  `python3 tools/mkbook.py` makes one.
- Some source files hold Mac Roman characters. An editor that saves them as
  UTF-8 will spoil them.
- `src/help.md` is the guide in the Help menu. If you change what Nova does,
  change it too.
- `src/icons.r`, `src/swatches.r` and `data/` are made by scripts in `tools/`.
- How books are saved is in [docs/FILES.md](docs/FILES.md).

## Trying a build

Building makes `build/Nova.dsk`, a disk image with Nova on it, to open in
whichever emulator you use. It is bigger than a floppy; for a real Mac, use
`build/Nova.bin`.

`tools/mksamples.py` makes the sample library in `samples/` into Mac files.
