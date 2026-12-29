Welcome to Nova. This guide is a Nova book itself, so reading it shows you how Nova works. Scroll through it, pick a chapter from the list on the left, or press Command-U to see every chapter on a card. Nothing you do here can change it. The last chapter lists every keyboard shortcut; Help > Keyboard Shortcuts goes straight there.

Nova began with two sparks: Sean Malseed of Action Retro, who uses AI to build new apps for classic Macs, and Hugh Howey’s NEO, which Nova borrows from shamelessly. The goal was simple: even fewer distractions than NEO, and to be *just* a little more modern than a typewriter.

# The Library

<!-- Your books on shelves: open, arrange, colour, and sort them. -->

Nova opens on your Library: your books, standing on shelves. Each cover shows the book’s title, with its words underneath. If you’ve set a word goal, a bar shows how close you are. If you change a book’s files in another program, the Library counts its words again.

- **To start a book**, click **+ New Book** on a shelf, or choose File > New Book (Command-N). Give it a name, and it opens on a fresh page.
- **To open a book**, double-click its cover, or select it and press Return.
- **To move a book**, drag its cover along the shelf or onto another one.
- **To go back to the Library**, choose Window > Library (Command-0). Your open books are in the same menu, as Command-1, Command-2, and so on.

## Shelves

Click **+ New Shelf** at the bottom for another shelf. Control-click a shelf’s name to rename it, move it up or down, remove it, or sort its books by title, by when they last changed, or by their words. Sorting happens once, so you can still drag the books around afterwards.

## A book’s details

Control-click a cover to open the book, set its word goal, choose its cover, or move it to the Trash.

**Get Info** (Command-I) has all of that in one window. It also shows how many chapters and words the book has, when it was made and last changed, and where it is on the disk. You can rename the book there too.

## Covers

A new book gets one of 27 designs, drawn in shades of its cover’s colour. To choose another, Control-click the cover and choose **Cover Design…**.

- **Another Like This** draws the same design again with everything in a new place, as often as you like.
- **Colour** is the cover’s colour.
- **Accent** is the bright colour that stands out. Automatic picks one to suit; on a black-and-white screen it’s always white.
- **Plain**, the first picture, is a cover with no design.

Covers are only for the Library. They aren’t printed or exported.

## Where it all lives

The Library is a folder called “Nova Library” on your startup disk. Each shelf is a folder in it, and each book is a folder of chapters. You can tidy it in the Finder too: Nova notices the next time you come back to the Library.

File > Add to Library brings in a book or a script from anywhere else.

# Writing

<!-- Typing, smart punctuation, and how the page looks. -->

Just start typing. That’s most of it.

Nova keeps your words looking like a book. The first letter of each chapter is a big drop cap, and quotation marks curl the right way as you type. Two hyphens become a dash — like that — and three full stops become an ellipsis… Press the space bar twice after a word, and you get a full stop and a space. If you’d rather Nova didn’t do any of this, turn off Book > Smart Punctuation.

Nova saves a couple of seconds after you stop typing. Command-S saves straight away, if it makes you feel better.

The line at the bottom of the window counts the book’s words, and today’s words against your daily goal.

## How the page looks

- **Font** shows the font you’re using and the ones you’ve used previously, and **More Fonts…** has the rest. **Font > Size** changes the size, and so do Command-+ and Command--.
- **Book > Page Colour** gives you White, Paper, Night, Amber, Green, two Solarized pages, and Blue. On a black-and-white screen it’s simply Dark Page.
- **Book > Drop Caps** turns the big first letters on and off.
- **Book > Justify Text** spreads each line to the right edge, as in a printed book.
- **Book > Typewriter Scrolling** keeps the line you’re writing in the middle of the window.

## Full screen

Window > Full Screen (Command-Shift-F or Command-Return) hides everything but the page. Move the pointer to the very top of the screen for the menus, or to the very bottom for your word counts. Press Esc to go back.

When you’re not in full screen, you can resize a window by dragging its bottom-right corner. Each book remembers its window’s size and place.

## Find and Replace

Edit > Find (Command-F) looks through the whole book. To change what it finds, fill in **Replace with**.

- **Find** selects the next one, and Command-G the one after that.
- **Replace & Find Again** (Command-R) changes the one selected and moves on. Skip any you’d rather keep with Command-G.
- **Replace All** changes every one at once. A single Undo brings them all back.

**Whole words only** stops “Ada” matching “Adam” or “Canada”.

Replacing a word keeps its capitals. Say you’re changing Ada to Mara: “Ada” becomes “Mara”, and a shouted “ADA” becomes “MARA”. If you only want to change “Ada” and leave “ADA” alone, tick **Match capitals**.

## Reading Aloud

Hearing your words is a good way to catch what your eyes slide past. **Edit > Read Aloud** (Command-Shift-U) reads on from the sentence the cursor is in, selecting each sentence as it goes. Select some words first and it reads just those. It skips Markdown marks, placeholders, notes, and footnotes. To hear a footnote, open it and select its words.

To stop, press any key or click. The cursor stays at the sentence it reached, so you can carry on from there.

Edit > Voice chooses who reads. The speed is set in the Mac’s own Speech control panel. Reading needs Apple’s speech software, PlainTalk/MacinTalk, which comes with later systems such as Mac OS 9 and can be added to System 7.

# Chapters and Sections

<!-- Return twice for a scene break, three times for a chapter. -->

When you finish a scene, press Return twice and a section break appears:

***

Press Return a third time and the break becomes a new chapter, numbered for you. Type its title on the heading line, or leave it blank. If you squeeze a chapter in between two others, the ones after it renumber themselves.

Anything before the first chapter is front matter, such as a dedication.

## Moving around

The **Chapter List** (Command-L) runs down the left of the window. Click a chapter to go to it, or drag it up or down to move it, words and all. A dot marks a chapter with placeholders in it.

The Chapter menu does the same from the keyboard, with Previous and Next Chapter (Command-[ and Command-]) and Move Chapter Up and Down. It also lists every chapter.

## Chapters without a number

A chapter isn’t numbered if it’s called Prologue, Epilogue, Preface, Foreword, Introduction, Acknowledgments, About the Author, Copyright, Dedication, or Epigraph. Nor is one called Part One, Part Two, and so on. You can add a title after a colon: “Prologue: The Storm”.

## Earlier versions

**Chapter > History** shows the chapter you’re in as it was on each day it changed, for the last two weeks. Choose a day to read it. A black bar beside a paragraph means it’s different now, or gone.

**Restore** puts that version back. Nova keeps a copy of the chapter as it was first, and Undo takes the restore back.

Before a big rewrite, choose **Chapter > Keep This Version**. It stays in the History until you delete it. A chapter is known by its title, so renaming it will start a new history.

# Formatting with Markdown

<!-- Stars, hashes, and the rest: plain text that looks finished. -->

Nova writes your book in Markdown: plain text, with a few marks that any Mac or PC can read. It hides the marks and shows what they mean.

- *Italic*: a star either side, `*like this*`.
- **Bold**: two stars either side, `**like this**`.
- _Underlined_: an underscore either side, `_like this_`. Most other Markdown programs show this as italics.
- ~~Struck out~~: two tildes either side, `~~like this~~`.
- Code: a backquote either side. \`like this\` comes out as `like this`.

You don’t need to type the marks. Select some words and Control-click or right-click them (on System 7, hold down Control and the mouse button) for Bold, Italic, Bold Italic, and Underline. **Case** is there too, to change them to Sentence case, lowercase, or UPPERCASE.

The paragraph you’re working in shows its marks, so you can change them. Book > Show Markdown (Command-M) shows them everywhere.

## Kinds of paragraph

These go at the start of a paragraph, with a space after:

- **A list**: a hyphen, as here, or a number followed by a full stop, such as `1.`
- **A quotation**: `>`
- **Verse**: `|` at the start of each line
- **A flush paragraph**, with no indent: `^`, or press Shift-Return

In all of these but the last, Return starts another line of the same kind. To finish a list or a quotation, press Return again on the empty line. In verse, that starts a new stanza, so press Return once more to finish.

# Placeholders and Footnotes

<!-- Notes to yourself, and notes for your readers. -->

## Placeholders

Don’t stop to look something up. Choose Book > Insert Placeholder (Command-T) and type a note to yourself, like [[check the tide tables]]. It sits in a dotted box until you deal with it. If you select some words first, they become the placeholder.

Next Placeholder (Command-J) finds the next one. The **Placeholder List** (Command-K) shows them all down the left of the window; click one to go there.

Placeholders are never printed or exported, so a forgotten one won’t embarrass you. Their words aren’t counted.

## Footnotes

A footnote is for your readers: a source, an aside, a date. Choose Book > Insert Footnote (Command-Shift-N) and type it, then press Return. It folds away into a small raised number. Click the number to open it again. Nova numbers the footnotes for you.

In the file, a footnote is written `like this.^[The note.]`

RTF and Word exports have real footnotes, which your word processor sets at the foot of the page. Printing and the other exports list them at the end of each chapter, except Markdown, which keeps them as they are.

# The Outline

<!-- Your book on index cards. Drag them to restructure. -->

Book > Outline (Command-U) lays your book out on index cards: one for each chapter, then a lettered one for each of its sections. A card shows the note you’ve added, or the first lines of the writing if there isn’t one, and how many words there are.

- **To write a note on a card**, click it to select it, then click it again: what happens there, who’s in it, what it’s for, etc. Press Return when you’re done, or Tab to go on to the next card.
- **To go to that place on the page**, double-click the card.
- **To move it**, drag it. The writing moves with it.
- **To make a chapter into a section**, drop it on the middle of another chapter’s card.
- **To add a card** after this one, press Option-Return. **+ Chapter** adds a chapter at the end.

Control-click a card for more. Esc or Command-U takes you back to the page, and Command-+ and Command-- make the cards bigger and smaller.

A card’s note goes with you: while you write in that part of the book, it appears just under your paragraph. Click Dismiss to hide it.

## Outline as List

Book > Outline as List shows the same thing with one line for each card, which is handy for planning. Return adds a chapter, and Tab and Shift-Tab turn a line into a section or a chapter. Click a line to write its note, or drag it to move it.

# Darlings and Loose Cards

<!-- Cut what doesn’t belong without losing it. -->

“Kill your darlings,” writers are told. Nova lets you keep them somewhere safe instead. Select a passage that has to go and choose Book > Send to Darlings (Command-D).

Book > Darlings shows everything you’ve cut. Select a passage to read it, and click **Restore** to put it back where it was. If Nova can’t find the spot any more, it goes at the end of its chapter, and Nova tells you.

***

**Loose cards** are scenes you haven’t placed yet. In the Outline, drag a section down to “Loose cards” below the board, and its writing goes with it. Click **+ Card** there for a new idea. When you know where a card belongs, drag it back onto the board.

# The Journal

<!-- Notes to yourself about the writing, day by day. -->

Every book and script can keep a journal: what you were thinking about the story, how the day went, what you had playing. Choose Book > Journal… to open it.

It opens on today’s entry, and your older ones are listed on the left. **New Entry** starts another. Nova fills in the date and time, how many words you’ve written today, and the chapter you were in. Add your **Mood** and what you’re **Listening to**, if you like, and write.

Use Command-I, Command-B, and Command-U for italic, bold, and underline. Tick **Show Markdown** to see the marks instead.

You can go back and change any entry. Nova saves when you pick another entry or click **Done**. The journal is never printed or exported with the book.

# Notes Pages

<!-- Research, plans, and reminders, beside the chapter they’re about. -->

Book > Notes… is a place for what isn’t the story: research, plans, things to fix. There’s a page for the whole book and one for each chapter. A script has a single page.

The window opens on the chapter you’re writing. Above its page, Nova shows the chapter’s note from the Outline and how many placeholders are still in it. **Go to Chapter** closes the window and takes you there.

Write as you do in the journal. Notes are never printed or exported, except to NEO.

A chapter’s notes stay with it when you rename or move it. If you delete the chapter, its notes are kept at the end of the list, marked “(gone)”. Empty the page to let them go.

# Goals and Sprints

<!-- A daily goal, a goal for the book, and a race against yourself. -->

Book > Progress shows how a book is coming along: its words, today’s words, and a chart of the last 30 days. Each day’s words are a grey bar, the whole book is a line, and its goal is a dotted line.

Set your **daily goal** there, and a **goal for the book**. The line at the bottom of the window keeps count of the day: “Today 312 of 1,000”.

- **Streak**: the days in a row you’ve met your daily goal, or written anything if you haven’t set one. Today can’t break it until it’s over.
- **Best day**: the most words you’ve written in one day.
- **Average**: words on the days you wrote, over the last 30.
- **An hour**: words for each hour of writing.
- **Today**: the minutes you spent writing, and the minutes the book was open in front of you.
- **At this pace**: when the book should reach its goal.

Nova keeps the figures in Statistics.csv, in the book’s folder, which any spreadsheet can open.

## Sprints

When you need a push, choose Book > Sprint and set a target, say 500 words. The line at the bottom counts your progress, and Nova tells you when you get there. Cutting words never counts against you. End Sprint stops early.

# Spelling

<!-- Checked when you ask, never while you write. -->

Nova never puts red lines under your words while you write: your story is full of names a dictionary hasn’t heard of. When you’re ready, choose Book > Check Spelling (Command-;).

Nova stops at each word it doesn’t know. Pick a suggestion and click **Change**, or **Change All** for every one. Or choose:

- **Ignore** to skip it this once, or **Ignore All** to skip it for as long as the book is open.
- **Learn** to add it to your own words, for every book.
- **Learn for Book** to add it to this book only.

Nova works out most of your characters’ names by itself. A word you’ve given a capital in the middle of a sentence at least twice counts as a name, and is suggested when you misspell it. Words all in capitals, or with numbers in them, aren’t checked.

Choose UK or US spelling at the bottom of the window.

# Series

<!-- Books that belong together, and the omnibus that opens them all. -->

The books of a series can stand together as a stack. Drag one cover onto another, and Nova asks for the series’ name. Drag more covers on to add them.

Double-click a stack to see its books. Drag them into reading order, double-click one to open it, or click **Take Out** to put it back on the shelf. Control-click a stack to rename it, or to **Unstack** it.

## The omnibus

**Omnibus**, the first line in a stack’s list, opens every book of the series in one window, in order. What you write there is saved in each book’s own chapters.

- The chapter list shows each book with its chapters under it. Click the arrow beside a book to fold it away; Option-click folds them all.
- Printing and exporting take in the whole series. Each book’s title gets a page of its own, and each book’s chapters are numbered from 1.
- The Outline, darlings, journal, notes, and history are those of the book the cursor is in.
- A chapter can be moved within its own book, but not into another.
- A book can be open by itself or in its omnibus, not both. Nova asks before it closes one to open the other.

Each book keeps its own front matter, unless you choose **One for the omnibus** under the stack’s list. Then the omnibus starts with front matter of its own, and the books’ stay out of it.

Scripts can be stacked too, as the episodes of a series. A series is all books or all scripts. Each script starts on a new page after its own title page, with its pages numbered from 1.

## Memory

A long series needs a lot of memory: four 100,000-word books take about 3.5 MB. Nova borrows what the Mac has spare. If there isn’t enough, turn on Virtual Memory in the Memory control panel and restart, or give Nova more memory in its Get Info window in the Finder.

# Pen Names and Shared Pages

<!-- Writing under several names, and the pages every book has. -->

## Pen names

The name you’re writing as is at the top of the Library. If you write under more than one, each can have shelves of its own.

Click the name and choose **Add a Pen Name…**. The Library then shows only that name’s shelves, and its books are printed and exported under that name. Click the name again to **Write as** another, to rename it, or to **Remove** it. Removing a name deletes nothing: its shelves and books go to your other name.

To give a book or a whole series to another name, drag its cover up to the name at the top. Your other names unfold below it, and you drop the cover on one.

If you give a book a byline of its own in Print Manuscript, it keeps that. A script keeps the author on its title page.

## Shared pages

Some pages are the same in every book, such as the copyright page or About the Author. Write them once: click the name at the top of the Library and choose **Shared Pages…**.

Copyright, Dedication, and Also By go before the book. Acknowledgments and About the Author go after it. **Add Page…** makes one of your own. A page you leave empty isn’t used.

Nova puts these pages around each of that name’s books when you print or export it. In a page, \[\[title\]\], \[\[author\]\], and \[\[year\]\] become the book’s title, your byline, and this year.

To leave them out of one book, untick **Include my shared pages** in its Get Info. A series has the same box in its window. Manuscripts and scripts never include them.

# Screenplays

<!-- Scripts in Fountain, laid out as you type. -->

To start a screenplay, Control-click a shelf’s name and choose **New Script…**. It opens with a title page, and **FADE IN:** ready below it. The title page has the title, today’s date, and your name. On the shelf, a script’s cover is white card held by brass brads.

Scripts are written in Fountain, a plain-text format that most screenwriting programs can open. Each script has a folder of its own on the shelf, with its journal, darlings, statistics, and backups beside it, just as a book has. You can also open a .fountain file from anywhere else with File > Open.

A script is always in Courier. Quotes stay straight, as they do on a typewriter.

## What you type

Nova works out what each line is from how you write it:

- **A scene heading** starts with INT., EXT., EST., or I/E, after a blank line.
- **A speaker** is a name in capitals, with what they say on the line right under it.
- **A parenthetical** is a line of speech in brackets, such as (beat).
- **A transition** is in capitals and ends in TO:, with a blank line before and after.
- **Anything else** is action.

If Nova guesses wrong, a mark at the start of the line settles it:

- `.` for a scene heading
- `!` for action
- `@` for a speaker whose name isn’t all in capitals
- `>` for a transition
- `> THE END <` for centred text
- `~` for a lyric
- `===` for a page break

Italics, bold, underlining, and placeholders work as they do in a book.

## Typing quickly

- **Return** goes to whatever usually comes next: from a speaker’s name to their speech, and after a speech or action to a new paragraph. **Shift-Return** is a plain new line.
- **Return on an empty line** after a speech offers the speaker who should answer. Press Return again to accept, or type another name.
- **Tab** changes what the line is: action, scene heading, speaker, or transition. Shift-Tab goes back. Under a speaker, Tab makes a parenthetical.
- **Names finish themselves.** Type the first two letters of a speaker in capitals, and Nova offers the rest in grey. Press Return to accept and go on to their speech, or Tab to accept and stay on the line. To turn it down, keep typing.

## Two people at once

For dual dialogue, put `^` after the second speaker’s name: `HUGO ^`. The two speeches sit side by side if the page is wide enough. On a small screen, hiding the sidebar (Command-L) helps.

## Notes to yourself

- **Placeholders**, \[\[like this\]\], as in a book.
- **Synopses**: a line starting with `=` under a scene heading says what the scene is for. It’s also the scene’s note in the Outline.
- **Acts**: a line starting with `#` begins an act or a section.
- **The boneyard**: anything between `/*` and `*/` is switched off but stays in the script, for a scene you’ve taken out and aren’t ready to lose.

All of these show on the page, but they’re never printed. The words in placeholders, synopses, and the boneyard aren’t counted.

## Scenes

In a script, the Chapter menu becomes the **Scene** menu, and the Chapter List the **Scene List**. It shows each scene’s length in eighths of a page. Click a scene to go there, or drag it to move it.

The Outline has a card for each scene, with its synopsis, and one for each act. Drag an act and all its scenes go with it. **+ Act** adds an act, and Option-Return adds a scene.

The line at the bottom shows the scene, the page you’re on, how many pages there are, and the running time, at about a minute a page. Pages are counted as they’ll print.

## Printing a script

File > Print sets a script the way scripts are sent out: in Courier 12, with the page number at the top right. Nova asks first about two things:

- **A title page**, made from the title lines at the top of the script. For a contact address with several lines, start each extra line with a space.
- **(CONT’D)** after a speaker’s name, when the same person speaks again after some action.

A speech that runs onto the next page is marked (MORE) and (CONT’D) for you.

## Final Draft and other programs

File > Export has **RTF**, **Word**, and **Plain Text**, which are laid out as the printed pages are, and **Final Draft**, which makes a .fdx file. Your notes go to Final Draft too. Printing and the other exports leave them out.

To bring in a script from Final Draft, choose its .fdx file in File > Open. Nova makes a new script from it on the shelf you last clicked, and leaves the .fdx file as it was. Final Draft’s own fonts, revision marks, and scene numbers don’t come with it.

# Bringing In Your Work

<!-- Manuscripts from Word, NEO, and other programs. -->

File > Bring In Manuscript… makes a book from something you wrote elsewhere. It reads Word files (.docx), RTF, plain text, Markdown, and NEO’s books. Nova finds the chapters, tells you how many there are, and asks for a name. Your original isn’t changed.

File > Import Chapters… brings a file’s chapters into the book you have open instead, after the chapter you’re in. Undo takes them out again.

## How Nova finds the chapters

A chapter starts at a heading, a page break, or a line such as “Chapter 7”, “CHAPTER SEVEN: The Mill”, “Prologue”, or “Part Two”. Nova numbers chapters itself, so it takes the old numbers away and keeps the titles. A line of only stars, #, or dashes becomes a section break. If the book starts with its title and a “by” line, Nova uses those too.

Look it over afterwards. A manuscript laid out in an unusual way may need a chapter joined or split by hand.

## Word and RTF

Headings, italic, bold, underline, and footnotes come with the text, and tracked changes come in as if accepted. Pictures, comments, headers, and footers are left out. A long novel can take a minute or two on an older Mac.

For an older Word file (.doc), save it as RTF in Word or another application, and bring that in.

## Books from NEO

NEO keeps each book in a folder of its own, with a name like “book-mxy5171h-mgzep”, in its “NEO Library” folder. Copy that whole folder to your classic Mac. If its name is longer than 31 letters, shorten it, or older Macs may not show it.

Then choose File > Bring In Manuscript…, open the folder and choose **book.json**. Nova brings in the chapters, outline cards, notes, darlings, goal, and the words you wrote each day. The cover, pictures, and NEO’s snapshots don’t come with them.

For a screenplay, export it from NEO as Fountain and open that.

# Looking After Your Books

<!-- Saving, backups, and what’s in a book’s folder. -->

Nova saves a couple of seconds after you stop typing, and once more when you close the book. It writes each chapter to a new file first and only then swaps it in, so a crash in the middle of a save can’t take a chapter with it.

Each day you open a book, Nova also makes a copy of it, and keeps the copies for two weeks. Chapter > History reads from them. If something goes badly wrong, you can open a day’s copy yourself: they’re in the “Backups” folder inside the book’s folder.

If another program changes a chapter while its book is open here, Nova’s own version takes its place the next time you change and save that chapter. The other version isn’t lost. Nova first puts a copy of it with the book’s backups, in a folder called “Changed elsewhere”, and keeps it until you throw it away.

Those copies are on the same disk as the book. Now and then, copy your Nova Library folder to another disk too.

***

A book’s folder holds:

- the book file, with Nova’s icon, which opens the whole book
- a file for each chapter, like “01 The Harbour.md”
- Notes.md, Journal.md, Darlings.md, and Cards.md, if you’ve used them
- Words.md, the words you taught it with Learn for Book
- Statistics.csv, the words and minutes for each day
- Settings.txt, the book’s word goal, cover, byline, and header, once you’ve set any of them
- Backups, the daily copies and the versions you kept

If the book file goes missing, Nova still knows the book by its numbered chapters, as long as its Backups folder or Statistics.csv is there. The next time you save, it puts the file back from the book’s backups, or makes a new one.

A book can also be a single Markdown file. Then these sit beside it, with the book’s name in front, and its copies go in a folder called “Nova Backups”.

# Printing and Exporting

<!-- On paper as it looks here, as a manuscript, or as a file. -->

- **File > Print** (Command-P) prints your book much as it looks on screen, with page numbers.
- **File > Print Manuscript** prints it the way publishers and agents expect: double-spaced, in Times or Courier, with a title page, a header on every page, and each chapter on a new page. Fill in your details once and Nova remembers them.

Choose US letter or A4 in File > Page Setup.

***

File > Export saves a copy in another format:

- **RTF** and **Word**, for word processors
- **RTF Manuscript** and **Word Manuscript**, laid out as Print Manuscript does, ready to send
- **Plain Text** and **Markdown**, for anything that reads text
- **HTML**, for a web page
- **EPUB**, for e-book readers
- **Final Draft**, for scripts
- **NEO Book**, to go on writing in NEO

A long novel can take a few minutes to export to Word on an older Mac. Placeholders and notes are left out of everything you print or export, except for NEO and Final Draft.

## NEO Book

This makes a folder with everything in it: the chapters, outline, notes, darlings, goal, and the words you wrote each day. Your own book isn’t changed. To open it in NEO:

1. Copy the whole folder into the “NEO Library” folder on the computer NEO is on. Its name has to start with “book-”.
2. In NEO, choose File > Reshelve a Book… and pick the book. If that isn’t in the menu, first turn on “Pen names and bound shelves” in NEO’s Options.

NEO has no quotations, lists, or subheadings, so those look a little different there. Covers, the journal, and chapter history stay in Nova. An omnibus can’t be exported this way, but each of its books can.

# Moving to a Modern Computer

<!-- Your books open on new Macs and PCs too. -->

Nova saves your books as Markdown in UTF-8, the standard text that modern Macs, PCs, and phones all read. Copy a book’s folder to a newer computer and it opens in any Markdown or text editor.

Nova can only draw the letters its fonts have. Any other, such as some accented letters, Cyrillic, Greek, or an emoji, shows as a code such as &#x142; while you’re writing in Nova. It isn’t lost: Nova saves it as the letter itself, so it’s right again on a modern computer. Treat the code as a single letter. If you cut half of it, it stops being one.

# Keyboard Shortcuts

<!-- Every shortcut and typing trick on one page. -->

Everything Nova does from the keyboard, in one place.

## Writing

- Return twice: a section break.
- Return three times: a new chapter.
- Shift-Return: a flush paragraph, with no indent.
- Two hyphens: a dash. Three full stops: an ellipsis. Two spaces: a full stop.
- Option-Left or Right Arrow: a word at a time.
- Command-Left or Right Arrow: the start or end of the line.
- Command-Up or Down Arrow: the start or end of the book.
- Option-Delete: delete a word.
- Command-Z: Undo. Command-Shift-Z: Redo.
- Command-F: Find and Replace. Command-G: Find Again. Command-R: Replace & Find Again.
- Command-M: Show Markdown.
- Command-T: Insert Placeholder.
- Command-J: Next Placeholder.
- Command-Shift-N: Insert Footnote.
- Command-D: Send to Darlings.
- Command-;: Check Spelling.
- Command-Shift-U: Read Aloud, and again to stop.
- Control-click: Cut, Copy, Paste, Bold, Italic, Bold Italic, Underline, Case, and more.

## Your book

- Command-[ and Command-]: Previous and Next Chapter, or Scene.
- Command-L: Chapter List, or Scene List.
- Command-K: Placeholder List.
- Command-U: Outline.
- Command-+ and Command--: larger and smaller text.
- Command-S: Save. Command-W: Close. Command-P: Print.
- Command-Shift-F or Command-Return: Full Screen. Esc: back to windows.

If you’re used to NEO, its Command-Shift-X for a placeholder and Command-Shift-D for darlings work here too.

Mac OS 8.5 and later show Shift shortcuts such as Command-Shift-Z in the menus. Earlier systems can’t, so those are listed here.

## Scripts

- Return: on to what usually comes next. Shift-Return: a plain new line.
- Tab and Shift-Tab: change what the line is.
- Return, Tab, or Right Arrow: accept a name Nova offers. Esc: turn it down.

## The Outline

- Click a selected card: write its note. Return: done.
- Tab and Shift-Tab: the next and previous card.
- Option-Return: a new card after this one.
- Arrow keys: move between cards.
- Double-click a card: go to the page there.
- Esc: back to the page.
- In the list: Return adds a chapter, Tab and Shift-Tab make a section or a chapter.

## The Library

- Command-0: the Library. Command-1, Command-2…: your open books.
- Command-N: New Book. Command-O: Open. Command-I: Get Info.
- Arrow keys: move between books. Return: open the book.
- Control-click a cover or a shelf’s name: more choices.
