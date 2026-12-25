# How Nova keeps books

Everything is plain text where it can be, so your words are never locked in.

## Books

A book is a folder by default. It holds `<book>.nova` and a Markdown file for
each chapter, such as `01 The Harbour.md`. `00 Front Matter.md` is whatever comes
before the first chapter.

Once they are used, the folder also has:

- `Notes.md`: notes on the whole book, then a section for each chapter that has
  any, starting with its name on a line beginning `## `
- `Journal.md`: the journal, with the newest entry first. Each entry starts with
  its date, on a line beginning `## `
- `Darlings.md`: passages cut from the book
- `Cards.md`: loose cards from the outline
- `Words.md`: words the spell checker has learned
- `Statistics.csv`: the words written and time spent each day, as a spreadsheet
- `Settings.txt`: the goal, byline, header and cover, one to a line, such as
  `Goal: 3000`
- `Backups`: a folder of daily copies, and any versions you chose to keep

A book can also be a single `.md` file with all its chapters in it. The same
files then sit beside it, with its name in front: `Small Hours Journal.md`.
Its backups go in a folder called `Nova Backups`.

The place you stopped and the window's size are in the resource fork of the
`.nova` file, or of the single `.md` file, with a copy of the settings and the
book's word count. Losing the resource fork loses your place, but none of the
words. If another program changes a book's files, the Library counts its words
again.

## The text

| Written | Means |
|---|---|
| `# Title` | a chapter |
| `***` | a new section |
| `<!-- note -->` just after a chapter or section starts | the note on its outline card |
| `[[note]]` | a placeholder |
| `^[note]` | a footnote |
| `*text*` | italics |
| `**text**` or `__text__` | bold |
| `_text_` | underlined (italics in most other Markdown programs) |
| `~~text~~` | struck out |

Some chapters get no number, such as Prologue, Epilogue and Dedication. The list
is in `src/unnumb.h`.

Nova saves its files in UTF-8, with the line endings modern Macs and Linux use (LF).
It can also open files in Mac Roman, the older Mac encoding, and with the line
endings of classic Macs (CR, a carriage return) or Windows (both). It converts them
the next time it saves them. In a book folder, that is only the chapters you have
changed; the others stay as they were until you change them too.

Classic Mac fonts only have the letters in Mac Roman. If a book uses another one,
such as ł, Nova shows a code in its place (`&#x142;`). The real letter is still
saved in the file, so nothing is lost.

## Screenplays

A script is a folder holding a [Fountain](https://fountain.io) file of the same
name: `Last Orders/Last Orders.fountain`. Its notes, journal and so on are in the
folder too, named as a book's are. Nova also opens a `.fountain` file on its own
from anywhere.

## The library

The library is the folder `Nova Library`, on the startup disk unless it has been
moved. Each folder in it is a shelf, and holds books.

- **A series** is a folder of books on a shelf. `<series>.omnibus` lists them in
  order, one name on each line.
- **`Shared Pages.md`** has the copyright page, About the Author and others that
  Nova puts around each book it prints or exports.
- **`Nova Library Order`** and **`Nova Pen Names`** are hidden files: the order of
  the shelves and books, and which shelves belong to which pen name.

## Names

A file's name on a classic Mac has at most 31 characters. Where a longer one
would be needed, Nova cuts it and adds a short code, so that two long names don't
end up the same (`CutName` in `src/doc.c`; examples in `tests/names.txt`).

## If you change any of this

The samples in `tests/` have to agree with it, so change them too. The comment at
the top of each source file has the finer points: `library.c`, `chapters.c`,
`letters.c`, `script.c` and `pages.c` for what is above, and `import.c`, `neo.c`,
`neoout.c` and `todocx.c` for other programs' files.

Two things to be careful with: never renumber the cover styles (`src/covers.c`),
and never drop a line you don't understand from the hidden files, as it may belong
to a pen name that isn't being shown.
