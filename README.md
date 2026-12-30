# Nova

A distraction-free writing app for classic Macs: System 7 to Mac OS 9.

![A chapter in Nova on Mac OS 9](docs/page.png)

Nova keeps your books on shelves, shows you a clean page, and stays out of the
way. It was written in 2026, for Macs from around 1990. It began with two
sparks: Sean Malseed of Action Retro, who uses AI to build new apps for classic
Macs, and Hugh Howey's [NEO](https://github.com/hughhowey/neo), which Nova
borrows from shamelessly. Nova isn't made or endorsed by either of them.

## What it does

- **A library** of books, series and scripts on shelves, with covers and word goals
- **Markdown** that hides itself as you write: chapters, scenes, italics,
  footnotes, drop caps
- **An outline** of index cards you can drag, with loose cards for later
- **Screenplays** in Fountain, with scene headings, dialogue and dual dialogue
  laid out as you type
- **Darlings** (cut passages, kept), notes pages, a journal, sprints, statistics
- **Spell checking**, US and UK, done when you ask and not while you write
- **Backups** and chapter history, kept for you
- **Reads** Word (.docx), RTF, text, Final Draft and NEO books, and **writes**
  Word, RTF, text, Markdown, HTML, EPUB and NEO books

Books are plain Markdown files in UTF-8, so they open anywhere.
[docs/FILES.md](docs/FILES.md) says exactly how they are kept.

| The library | The outline |
|---|---|
| ![Shelves of books](docs/library.png) | ![Chapters as index cards](docs/outline.png) |

## What it needs

- A 68K Mac, or a Power Mac running Nova in its built-in 68K emulation
- System 7 or later, up to Mac OS 9
- 2 MB of free memory at the least; it asks for 4 MB

It has been used on a real SE/30, and in emulators under System 7.0,
System 7.5 and Mac OS 9.2.2. Printing has only been checked by working out the
pages: nobody has yet put it on paper.

## Getting it

The Releases page has Nova in two forms:

- **`Nova.dsk`**, a 1.44 MB floppy image, plain with no header. An emulator can
  use it as it is. For a real Mac with a high-density floppy drive, write it to a
  floppy on another computer.
- **`Nova.bin`**, Nova alone, in MacBinary. Get it to the Mac however you
  usually move files, and open it there with StuffIt Expander.

Copy Nova to your hard disk and open it. `Nova_Samples.dsk`, a floppy image too,
has some short books and scripts to try. Help > Nova Help is the guide.

Double-clicking a `.dsk` in the Finder won't open it by itself: System 7 needs a
disk image program for that, and not all of them read a plain image.

Keep backups of anything that matters to you, as with any new program.

## Building it

You need [Retro68](https://github.com/autc04/Retro68) and Python 3.

    mkdir build && cd build
    cmake .. -DCMAKE_TOOLCHAIN_FILE=<Retro68-build>/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake
    make

This makes `Nova.bin`, the same file as on the Releases page.
[CONTRIBUTING.md](CONTRIBUTING.md) has the tests and how the code is laid out.

## How it was made

Nova was written with Claude, Anthropic's AI, and tested by a person on a real
Macintosh SE/30 and on emulated classic Macs.

## Licence

MIT: see [LICENSE](LICENSE). NEO's notice and the spelling dictionary's are in
[THIRD-PARTY.md](THIRD-PARTY.md).
