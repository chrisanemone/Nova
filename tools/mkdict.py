#!/usr/bin/env python3
"""Makes Nova's dictionary from SCOWL (wordlist.aspell.net, Kevin Atkinson).

    python3 tools/mkdict.py <scowl>/final

writes data/dict-common.dat, dict-us.dat and dict-uk.dat (and their
.idx), which nova.r reads into 'NOdw' and 'NOdx' resources 128, 129, 130.

The words are SCOWL's up to size 60 (the size spell checkers use): the
English list, and the American and British variants (British with both
-ise and -ize). A possessive ("cat's") is left out when its stem is there:
Nova accepts 's after any word it knows.

A list is sorted by its bytes in Mac Roman and front-coded: each word is a
byte, 0-31, of how many letters it shares with the word before, then the
rest of its letters (every letter is 32 or more). It is cut into blocks of
about 512 bytes, each starting with a whole word; the index has, for each
block, where it starts (a long), how many words come before it (a long)
and its first word (a Str31, 32 bytes).

The .vc and .com files have a bit for each word, in order (the high bit of
a byte first); the two say how common it is, by SCOWL's size: both set,
10 (the most common); .vc only, 20; .com only, 35; neither, the rest.
Suggestions offer the most common first.
"""
import os
import struct
import sys

SIZES = [10, 20, 35, 40, 50, 55, 60]
KINDS = ['words', 'upper', 'contractions', 'abbreviations', 'proper-names']
BLOCK = 512
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'data')


def load(final, prefix, upto=60):
    out = set()
    for kind in KINDS:
        for n in SIZES:
            if n > upto:
                continue
            p = os.path.join(final, '%s-%s.%d' % (prefix, kind, n))
            if not os.path.exists(p):
                continue
            for w in open(p, encoding='latin-1').read().split('\n'):
                w = w.strip()
                if not w:
                    continue
                try:
                    b = w.encode('mac_roman')
                except UnicodeEncodeError:
                    continue
                if len(b) <= 31 and min(b) >= 32:
                    out.add(b)
    return out


def possessives(words, known):
    return {w for w in words if not (w.endswith(b"'s") and w[:-2] in known)}


def write(name, words, common, very):
    words = sorted(words)
    for ext, which in (('.com', common), ('.vc', very)):
        bits = bytearray((len(words) + 7) // 8)
        for i, w in enumerate(words):
            if w in which:
                bits[i // 8] |= 0x80 >> (i % 8)
        open(os.path.join(OUT, name + ext), 'wb').write(bits)
    data = bytearray()
    index = bytearray()
    count = 0
    prev = b''
    start = 0
    for i, w in enumerate(words):
        if len(data) - start >= BLOCK or not data:
            start = len(data)
            index += struct.pack('>ll', start, i) + bytes([len(w)]) + w.ljust(31, b'\0')
            count += 1
            prev = b''
        p = 0
        while p < min(len(w), len(prev), 31) and w[p] == prev[p]:
            p += 1
        data += bytes([p]) + w[p:]
        prev = w
    open(os.path.join(OUT, name + '.dat'), 'wb').write(data)
    open(os.path.join(OUT, name + '.idx'), 'wb').write(struct.pack('>h', count) + index)
    print('%s: %d words, %d bytes in %d blocks' % (name, len(words), len(data), count))


def main(final):
    os.makedirs(OUT, exist_ok=True)
    common = load(final, 'english')
    us = load(final, 'american') - common
    uk = (load(final, 'british') | load(final, 'british_z')) - common
    s10, s20, s35 = set(), set(), set()
    for prefix in ('english', 'american', 'british', 'british_z'):
        s10 |= load(final, prefix, 10)
        s20 |= load(final, prefix, 20)
        s35 |= load(final, prefix, 35)
    very = s20                          # 10 and 20
    often = s10 | (s35 - s20)           # 10 and 35
    write('dict-common', possessives(common, common), often, very)
    write('dict-us', possessives(us, common | us), often, very)
    write('dict-uk', possessives(uk, common | uk), often, very)
    # the licence goes with the words (SCOWL's Copyright file, in full)
    text = open(os.path.join(final, '..', 'Copyright'), encoding='latin-1').read()
    open(os.path.join(OUT, 'scowl.txt'), 'wb').write(
        text.replace('\r\n', '\n').replace('\n', '\r').encode('mac_roman', 'replace'))


if __name__ == '__main__':
    main(sys.argv[1])
