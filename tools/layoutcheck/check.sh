#!/bin/sh
# Checks that Nova's layout, Markdown parsing and import still give exactly
# the same results as the reference copy in ref/ (taken 2026-12-05, after
# the open-time work; brought up to date 2026-12-14, after a
# round of fixes and UTF-8 files). Runs natively, with stub fonts whose widths depend on
# font, size and face. Compares every display line and every paragraph's
# style bytes for a generated novel and markup fuzz books, with markup shown
# and hidden, and with the gap buffer's gap at several places.
#
#   sh tools/layoutcheck/check.sh
#
# When a change is meant to alter layout, refresh ref/ from src/ afterwards.
H=$(cd "$(dirname "$0")" && pwd); SRC="$H/../../src"; W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
"$H/build.sh" "$H/ref" "$W/ref" && "$H/build.sh" "$SRC" "$W/cur" || exit 1
python3 "$H/../mkbook.py" 100000 "$W/book.md" > /dev/null
python3 "$H/fuzz.py" 5 > "$W/fuzz.md"; python3 "$H/fuzz.py" 6 > "$W/fuzz2.md"
ok=1
# (the three books side by side, each into files of its own)
for f in book fuzz fuzz2; do (
for m in 0 1; do for mode in l p; do for gp in end 0 7 -3; do
  a=""; [ $gp != end ] && a=$gp
  "$W/ref" "$W/$f.md" $m 1 $mode $a > "$W/r-$f.txt" 2>/dev/null
  "$W/cur" "$W/$f.md" $m 1 $mode $a > "$W/c-$f.txt" 2>/dev/null
  cmp -s "$W/r-$f.txt" "$W/c-$f.txt" || { echo "DIFF $f marks=$m mode=$mode gap=$gp"; : > "$W/bad"; }
done; done; done ) & done
wait
[ -f "$W/bad" ] && ok=0
# Markdown import (doc.c's ImportMarkdown), on the books and messy inputs
cd "$W" && python3 "$H/mkimp.py" "$H/ref/doc.c" "$SRC/doc.c" && \
  gcc -std=gnu99 -O2 -w -I"$H/inc" -I"$SRC" -include "$H/inc/stub.h" -o imp imp.c \
      "$H/stubs.c" "$SRC/markdown.c" "$SRC/buffer.c" "$SRC/layout.c" "$SRC/bone.c" || exit 1
for s in 1 2 3; do python3 "$H/mkin.py" $s > "in$s.md"; done
for f in book.md fuzz.md in1.md in2.md in3.md; do ./imp "$f" > /dev/null || { echo "DIFF import $f"; ok=0; }; done
# Editing: thousands of random edits through the editor's path (typing
# runs, jumps, deletions, new paragraphs, markup), each layout checked
# against a fresh layout of the same text. Catches mistakes in the pending
# line shift and in re-wrapping only the touched paragraphs.
"$H/build.sh" "$SRC" "$W/edits" -DEDITS || exit 1
head -c 60000 "$W/fuzz.md" > "$W/small.md"
for s in 1 2 3; do ("$W/edits" "$W/small.md" $((s % 2)) 1 e $s 1 > "$W/e$s.txt" || { cat "$W/e$s.txt"; : > "$W/bad"; }) & done
"$W/edits" "$W/book.md" 0 1 e 9 97 > "$W/e.txt" || { cat "$W/e.txt"; ok=0; }
wait
# Lazy layout (placeholders wrapped on demand and in idle slices) must end
# up exactly as LayoutAll; and the random edits again, starting from
# placeholders, with on-demand wrapping mixed in: the line at the top of the
# window must stay put and the chapter index must stay right.
for f in book fuzz; do for m in 0 1; do
  "$W/ref" "$W/$f.md" $m 1 l > "$W/r.txt" 2>/dev/null
  "$W/edits" "$W/$f.md" $m 1 z > "$W/c.txt" 2>/dev/null
  cmp -s "$W/r.txt" "$W/c.txt" || { echo "DIFF lazy $f marks=$m"; ok=0; }
done; done
for s in 4 5 6; do ("$W/edits" "$W/small.md" $((s % 2)) 1 e $s 1 z > "$W/e$s.txt" || { cat "$W/e$s.txt"; : > "$W/bad"; }) & done
wait
[ -f "$W/bad" ] && ok=0
[ $ok = 1 ] && echo "layoutcheck: all identical to ref/, random edits and lazy layout match fresh layouts"
