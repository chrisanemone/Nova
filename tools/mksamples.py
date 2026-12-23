#!/usr/bin/env python3
"""Make the sample library (samples/) into Mac files.

    python3 tools/mksamples.py [out folder] [today, as 2026-12-21]

samples/library is written as Nova keeps a library, but for what depends
on the day: {D-3 21:40} is a date and time three days ago, {W-3 in 3. Low
Water} the line Nova writes in a journal entry, Backups/D-4 the chapters
that were different four days ago, Backups/K-9 versions kept then. This
fills those in, works out Statistics.csv so that it ends at the words the
book has, finds where each darling was cut, and writes in the out folder:

    Nova Samples.dsk   a 1.44 MB floppy with a whole Nova Library and Nova
                       (needs hfsutils)
    Nova Samples.img   the same for Disk Copy, which opens it on the desktop
                       (its type, for the OS 9 VM's shared folder, is in
                       the .idump. The files can't go by way of that folder:
                       it hides names of 31 letters, as kept versions' are)

Progress charts the last 30 days, so run it again when they get old.
"""
import datetime, io, os, random, re, struct, subprocess, sys, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', 'samples')
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', 'build', 'samples')
TODAY = datetime.date.fromisoformat(sys.argv[2]) if len(sys.argv) > 2 else datetime.date.today()

# a book: the days ago its record starts and ends, days off, a day words
# were cut, its goal, its cover's colour (nova.r's Colours menu, from 0:
# Automatic) and design (covers.c's style, and the chance above it)
BOOKS = {
    'Novels/The Lamp at Skerry Point': (27, 1, 6, 13, 3000, 8, 9 | 77 << 8),
    'Novels/The Weir Books/Low Weir': (44, 34, 2, None, 0, 5, 6 | 12 << 8),
    'Novels/The Weir Books/High Weir': (22, 12, 2, 15, 0, 6, 11 | 5 << 8),
    'Scripts/Last Orders': (10, 2, 2, 5, 0, 0, 0),
    'Scripts/Radio Skerry/Good Evening': (19, 17, 0, None, 0, 0, 0),
    'Scripts/Radio Skerry/Good Night': (16, 15, 0, None, 0, 0, 0),
    'Small Hours Press/Small Hours': (15, 5, 3, None, 500, 10, 19 | 3 << 8),
}
SERIES = {      # the books in order, one front matter, the goal
    'Novels/The Weir Books': (['Low Weir', 'High Weir'], 1, 1000),
    'Scripts/Radio Skerry': (['Good Evening', 'Good Night'], 0, 0),
}
ORDER = [('Novels', ['The Lamp at Skerry Point', 'The Weir Books']),
         ('Scripts', ['Last Orders', 'Radio Skerry']),
         ('Small Hours Press', ['Small Hours.md'])]
PENS = [('* Ellen Marsh', []), ('Jo Carrow', ['Small Hours Press'])]

COMPANIONS = ('Darlings.md', 'Cards.md', 'Words.md', 'Journal.md', 'Notes.md', 'Statistics.csv')
files = {}      # path: (data, type, creator, resources, hidden)


def day(n):
    return TODAY - datetime.timedelta(days=n)


def put(path, data, ftype='TEXT', creator='NOVa', res=(), hidden=False, when=None):
    """when: its dates (History goes by a kept version's); else this morning"""
    when = when or datetime.datetime.combine(TODAY, datetime.time(9))
    for part in path.split('/'):
        assert len(part.encode('mac_roman')) <= 31, 'too long a name for a Mac: ' + part
    files[path] = (data if isinstance(data, bytes) else data.encode('utf-8'), ftype, creator, list(res), hidden, when)


def words(t, script=False):
    """Nova's count (CountSpan in src/doc.c): runs between spaces and dashes with
    a letter in them, but not a card's note, a placeholder, a synopsis or the
    boneyard."""
    if script:
        t = re.sub(r'/\*.*?\*/', ' ', t, flags=re.S)
        t = re.sub(r'^=.*$', ' ', t, flags=re.M)
    t = re.sub(r'<!--.*?(-->|$)', ' ', t, flags=re.M)
    t = re.sub(r'(?<!\\)\[\[((?!\[\[|\n\n)' + ('.' if script else '[^\n]') + r')*?\]\]', '', t, flags=re.S)
    return len([w for w in re.split('[\\s\u2013\u2014]+', t) if re.search(r'[^\W_]', w)])


def statistics(name, total):
    """{days ago: (start, end, minutes writing, open)}, the last ending at total."""
    first, last, off, cut, _, _, _ = BOOKS[name]
    rnd = random.Random(name)
    days = list(range(first, last - 1, -1))
    needed = needed_days.get(name, set())
    free = [d for d in days if d not in needed and d not in (first, last, cut)]
    for d in rnd.sample(free, min(off, len(free))):
        days.remove(d)
    lost = max(20, total // 25) if cut else 0
    share = {d: rnd.uniform(0.5, 1.6) for d in days if d != cut}
    left, rows, at = total + lost, {}, 0
    k = left / sum(share.values())
    for i, d in enumerate(days):
        if d == cut:
            end = max(0, at - lost)
        elif d == days[-1]:
            end = total
        else:
            end = at + max(5, round(share[d] * k))
        w = max(0, end - at)
        writing = max(4, round(w / rnd.uniform(6, 11))) if d != cut else 25
        rows[d] = (at, end, writing, writing + rnd.randint(3, 40))
        at = end
    return rows


def fill(t, name):
    """The dates and the journal's lines."""
    t = re.sub(r'\{D-(\d+) (\d+):(\d+)\}', lambda m: stamp(*map(int, m.groups())), t)

    def line(m):
        s, e = stats[name][int(m[1])][:2]
        return '*%d words today, in %s*' % (max(0, e - s), m[2])
    return re.sub(r'\{W-(\d+) in (.*?)\}', line, t)


def stamp(n, h, m):
    d = day(n)
    return '%s, %s %d, %d %d:%02d %s' % (d.strftime('%a'), d.strftime('%b'), d.day, d.year,
                                         h % 12 or 12, m, 'PM' if h >= 12 else 'AM')


def darlings(t, chapters):
    """'{D-3 21:40}|3. Low Water|words before|words after' and the passage."""
    out = ['<!-- Passages cut from this book with Send to Darlings, newest first. '
           'Nova reads this file back: keep the note above each one. -->\n']
    for m in re.finditer(r'^(\{D.*?\})\|(.*?)\|(.*?)\|(.*?)\n(.*?)\n?(?=^\{D|\Z)', t, flags=re.S | re.M):
        when, where, before, after, text = m.groups()
        whole = [p for c in chapters for p in c.split('\n') if before + after in p]
        assert len(whole) == 1, 'no place for the darling: ' + text
        i = whole[0].index(before + after) + len(before)
        out.append('<!-- darling\ndate: %s\nfrom: %s\nbefore: %s\nafter: %s\n-->\n%s\n' % (
            when, where, whole[0][max(0, i - 60):i], whole[0][i:i + 60], text))
    return '\n'.join(out)


def counts(goal, colour, design):
    return ('FOwc', 128, struct.pack('>iiiii', -1, goal, colour, 0, design))


def read(p):
    return open(p, encoding='utf-8').read()


# ---- the library

lib = os.path.join(SRC, 'library')
needed_days, stats = {}, {}
for name in BOOKS:
    d = os.path.join(lib, name)
    single = not os.path.isdir(d)
    leaf = os.path.basename(name)
    own = (lambda f: os.path.join(lib, name + ' ' + f)) if single else (lambda f: os.path.join(d, f))
    prefix = 'Nova Library/' + (name + ' ' if single else name + '/')
    if os.path.exists(own('Journal.md')):
        needed_days[name] = {int(x) for x in re.findall(r'\{W-(\d+)', read(own('Journal.md')))}
    script = not single and os.path.exists(os.path.join(d, leaf + '.fountain'))
    if single:
        chapters = {leaf + '.md': read(os.path.join(lib, name + '.md'))}
    elif script:
        chapters = {leaf + '.fountain': read(os.path.join(d, leaf + '.fountain'))}
    else:
        chapters = {f: read(os.path.join(d, f)) for f in sorted(os.listdir(d)) if re.match(r'\d\d ', f)}
    stats[name] = statistics(name, sum(words(t, script) for t in chapters.values()))
    goal, colour, design = BOOKS[name][4:]
    made, last = (datetime.datetime.combine(day(d), datetime.time(20)) for d in BOOKS[name][:2])
    if single:
        put('Nova Library/%s.md' % name, chapters[leaf + '.md'], res=[counts(goal, colour, design)], when=made)
    elif script:
        put(prefix + leaf + '.fountain', chapters[leaf + '.fountain'], res=[counts(goal, colour, design)], when=made)
    else:
        put(prefix + leaf + '.nova', b'', 'NOVb', res=[counts(goal, colour, design)], when=made)
        for f, t in chapters.items():
            put(prefix + f, t, when=last)
    for f in COMPANIONS:
        if f == 'Statistics.csv':
            t = 'Date,Words at start,Words at end,Words written,Minutes writing,Minutes open\n' + ''.join(
                '%s,%d,%d,%d,%d,%d\n' % (day(n), a, b, max(0, b - a), w, o)
                for n, (a, b, w, o) in stats[name].items())
        elif os.path.exists(own(f)):
            t = read(own(f))
            if f == 'Darlings.md':
                t = darlings(t, chapters.values())
        else:
            continue
        put(prefix + f, fill(t, name), when=last)
    b = os.path.join(d, 'Backups')
    for back in sorted(os.listdir(b)) if os.path.isdir(b) else ():
        kind, n = back[0], int(back[2:])
        old = {f: read(os.path.join(b, back, f)) for f in os.listdir(os.path.join(b, back))}
        at = datetime.datetime.combine(day(n), datetime.time(17))
        if kind == 'K':
            for f, t in old.items():
                # cut to 31 letters, as Nova does
                put(prefix + 'Backups/Kept/' + ('%s %s' % (day(n), f[:-3]))[:28] + '.md', t,
                    when=datetime.datetime.combine(day(n), datetime.time(int(f[:2]), int(f[3:5]))))
        elif script:
            put(prefix + 'Backups/%s %s.fountain' % (day(n), leaf), old[leaf + '.fountain'], when=at)
        else:
            put(prefix + 'Backups/%s/%s.nova' % (day(n), leaf), b'', 'NOVb', when=at)
            for f, t in dict(chapters, **old).items():
                put(prefix + 'Backups/%s/%s' % (day(n), f), t, when=at)

for name, (books, front, goal) in SERIES.items():
    leaf = os.path.basename(name)
    res = [('FOwc', 128, struct.pack('>iii', -1, goal, 0))]
    if front:
        res.append(('FOom', 128, struct.pack('>h', 1)))
        put('Nova Library/%s/Front Matter.md' % name, read(os.path.join(lib, name, 'Front Matter.md')))
    put('Nova Library/%s/%s.omnibus' % (name, leaf), '\r'.join(books) + '\r', 'NOVs', res=res)

put('Nova Library/Nova Library Order', ''.join(s + '\r' + ''.join('\t' + b + '\r' for b in bs) for s, bs in ORDER), hidden=True)
put('Nova Library/Nova Pen Names', ''.join(p + '\r' + ''.join('\t' + s + '\r' for s in ss) for p, ss in PENS), hidden=True)
put('Nova Library/Shared Pages.md', read(os.path.join(lib, 'Shared Pages.md')))
put('Start Here.md', read(os.path.join(SRC, 'Start Here.md')))

# ---- the story to bring in, three ways

story = [l for l in read(os.path.join(SRC, "The Clockmaker's Boat.txt")).split('\n') if l]
BOAT = "To Bring In/The Clockmaker's Boat"


def runs(t):
    """[(text, bold, italic, underline)], ('^', note) for a footnote"""
    out = []
    for p in re.split(r'(\^\[.*?\]|\*.+?\*|_.+?_)', t):
        if p.startswith('^['):
            out.append(('^', p[2:-1]))
        elif len(p) > 2 and p[0] == p[-1] and p[0] in '*_':
            out.append((p[1:-1], p[0] == '*', p[0] == '_'))
        elif p:
            out.append((p, False, False))
    return out


def kind(l):
    m = re.match(r'=([TAH]) (.*)', l)
    return (m[1], m[2]) if m else ('S' if l == '* * *' else 'P', l)


def rtf():
    def esc(t):
        return ''.join('\\' + c if c in '\\{}' else c if ord(c) < 128 else
                       "\\'%02x" % c.encode('cp1252')[0] for c in t)
    o = ['{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0\\froman Times New Roman;}}'
         '{\\stylesheet{\\s0\\f0\\fs24 Normal;}{\\s1\\b\\f0\\fs32 heading 1;}{\\s2\\qc\\b\\f0\\fs40 Title;}}\n']
    first = True
    for l in story:
        k, t = kind(l)
        o.append({'T': '\\pard\\plain\\s2\\qc\\f0\\b\\fs40 ', 'A': '\\pard\\plain\\qc\\f0\\fs24 ',
                  'H': '\\pard\\plain\\s1%s\\f0\\b\\fs32 ' % ('' if first else '\\pagebb'),
                  'S': '\\pard\\plain\\qc\\f0\\fs24 '}.get(k, '\\pard\\plain\\fi360\\f0\\fs24 '))
        first = first and k != 'H'
        for r in ([(t, False, False)] if k == 'S' else runs(t)):
            if r[0] == '^':
                o.append('{\\super\\chftn}{\\footnote\\pard\\plain\\f0\\fs20 {\\super\\chftn} %s}' % esc(r[1]))
            else:
                o.append('{%s%s}' % ('\\i ' if r[1] else '\\ul ' if r[2] else '', esc(r[0])))
        o.append('\\par\n')
    return (''.join(o) + '}').encode('ascii')


def docx():
    ns = 'xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"'
    head = '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
    rel = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships/'
    pkg = 'http://schemas.openxmlformats.org/package/2006/'
    ct = 'application/vnd.openxmlformats-officedocument.wordprocessingml.'
    notes, body, first = [], [], True

    def esc(t):
        return t.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')

    def run(t, p=''):
        return '<w:r>%s<w:t xml:space="preserve">%s</w:t></w:r>' % (p and '<w:rPr>%s</w:rPr>' % p, esc(t))
    for l in story:
        k, t = kind(l)
        c = ''
        for r in ([(t, False, False)] if k == 'S' else runs(t)):
            if r[0] == '^':
                notes.append(r[1])
                c += '<w:r><w:rPr><w:vertAlign w:val="superscript"/></w:rPr><w:footnoteReference w:id="%d"/></w:r>' % len(notes)
            else:
                c += run(r[0], '<w:i/>' if r[1] else '<w:u w:val="single"/>' if r[2] else '')
        p = {'T': '<w:pStyle w:val="Title"/>', 'A': '<w:jc w:val="center"/>', 'S': '<w:jc w:val="center"/>',
             'H': '<w:pStyle w:val="Heading1"/>' + ('' if first else '<w:pageBreakBefore/>')}.get(k, '<w:ind w:firstLine="360"/>')
        first = first and k != 'H'
        body.append('<w:p><w:pPr>%s</w:pPr>%s</w:p>' % (p, c))
    parts = {
        '[Content_Types].xml': '<Types xmlns="%scontent-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/>' % pkg +
            ''.join('<Override PartName="/word/%s.xml" ContentType="%s%s+xml"/>' % (n, ct, t) for n, t in
                    (('document', 'document.main'), ('styles', 'styles'), ('footnotes', 'footnotes'))) + '</Types>',
        '_rels/.rels': '<Relationships xmlns="%srelationships"><Relationship Id="rId1" Type="%sofficeDocument" Target="word/document.xml"/></Relationships>' % (pkg, rel),
        'word/_rels/document.xml.rels': '<Relationships xmlns="%srelationships">' % pkg +
            ''.join('<Relationship Id="rId%d" Type="%s%s" Target="%s.xml"/>' % (i, rel, n, n) for i, n in ((1, 'styles'), (2, 'footnotes'))) + '</Relationships>',
        'word/document.xml': '<w:document %s><w:body>%s<w:sectPr/></w:body></w:document>' % (ns, ''.join(body)),
        'word/styles.xml': '<w:styles %s><w:style w:type="paragraph" w:default="1" w:styleId="Normal"><w:name w:val="Normal"/></w:style>'
            '<w:style w:type="paragraph" w:styleId="Title"><w:name w:val="Title"/><w:basedOn w:val="Normal"/><w:pPr><w:jc w:val="center"/></w:pPr><w:rPr><w:b/><w:sz w:val="40"/></w:rPr></w:style>'
            '<w:style w:type="paragraph" w:styleId="Heading1"><w:name w:val="heading 1"/><w:basedOn w:val="Normal"/><w:pPr><w:keepNext/><w:outlineLvl w:val="0"/></w:pPr><w:rPr><w:b/><w:sz w:val="32"/></w:rPr></w:style></w:styles>' % ns,
        'word/footnotes.xml': '<w:footnotes %s><w:footnote w:type="separator" w:id="-1"><w:p><w:r><w:separator/></w:r></w:p></w:footnote><w:footnote w:type="continuationSeparator" w:id="0"><w:p><w:r><w:continuationSeparator/></w:r></w:p></w:footnote>' % ns +
            ''.join('<w:footnote w:id="%d"><w:p><w:r><w:rPr><w:vertAlign w:val="superscript"/></w:rPr><w:footnoteRef/></w:r>%s</w:p></w:footnote>' % (i + 1, run(' ' + n)) for i, n in enumerate(notes)) + '</w:footnotes>'}
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
        for n, t in parts.items():
            i = zipfile.ZipInfo(n, (TODAY.year, TODAY.month, TODAY.day, 12, 0, 0))
            i.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(i, head + t)
    return b.getvalue()


put(BOAT + '.docx', docx(), 'WXBN', 'MSWD')
put(BOAT + '.rtf', rtf(), 'RTF ', 'MSWD')
put(BOAT + '.txt', '\r'.join(re.sub(r'\^\[.*?\]|[*_](?=\S)|(?<=\S)[*_]', '', kind(l)[1]) if kind(l)[0] != 'S' else l
                             for l in story).encode('mac_roman'), 'TEXT', 'ttxt')
put('To Bring In/The Night Ferry.fdx', open(os.path.join(SRC, 'The Night Ferry.fdx'), 'rb').read(), 'TEXT', 'ttxt')


# ---- out

def fork(res):
    """a resource fork"""
    if not res:
        return b''
    data, refs, types = b'', {}, []
    for t, i, d in res:
        if t not in types:
            types.append(t)
        refs.setdefault(t, []).append(struct.pack('>hHI', i, 0xFFFF, len(data)) + bytes(4))
        data += struct.pack('>I', len(d)) + d
    tl, rl = struct.pack('>H', len(types) - 1), b''
    for t in types:
        tl += t.encode('mac_roman') + struct.pack('>HH', len(refs[t]) - 1, 2 + 8 * len(types) + len(rl))
        rl += b''.join(refs[t])
    m = bytes(24) + struct.pack('>HH', 28, 28 + len(tl) + len(rl)) + tl + rl
    return struct.pack('>IIII', 256, 256 + len(data), len(data), len(m)) + bytes(240) + data + m


def macbinary(name, data, ftype, creator, rsrc, hidden, when):
    n = name.encode('mac_roman')
    when = int((when - datetime.datetime(1904, 1, 1)).total_seconds())
    h = bytearray(128)
    h[1] = len(n)
    h[2:2 + len(n)] = n
    h[65:73] = (ftype + creator).encode('mac_roman')
    h[73] = 0x40 if hidden else 0
    h[83:99] = struct.pack('>IIII', len(data), len(rsrc), when, when)
    h[122] = h[123] = 129
    c = 0
    for b in h[:124]:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    h[124:126] = struct.pack('>H', c)

    def pad(b):
        return b + bytes(-len(b) % 128)
    return bytes(h) + pad(data) + pad(rsrc)


def diskcopy(raw, name):
    """a disk as a Disk Copy 4.2 image"""
    check = 0
    for w in struct.unpack('>%dH' % (len(raw) // 2), raw):
        check = (check + w) & 0xFFFFFFFF
        check = (check >> 1) | ((check & 1) << 31)
    n = name.encode('mac_roman')
    return (bytes([len(n)]) + n + bytes(63 - len(n)) + struct.pack('>IIII', len(raw), 0, check, 0) +
            bytes([3, 0x22, 1, 0]) + raw)


def disk(img):
    """an HFS disk, by hfsutils (its own HOME, so nobody's mounted disk changes)"""
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(os.environ, HOME=tmp)

        def h(*a):
            subprocess.run(a, check=True, env=env, stdout=subprocess.DEVNULL)
        with open(img, 'wb') as f:
            f.truncate(1440 << 10)
        h('hformat', '-l', 'Nova Samples', img)
        todo = [(p, macbinary(os.path.basename(p), d, t, c, fork(r), hid, w), hid) for p, (d, t, c, r, hid, w) in files.items()]
        for b in ('Nova',):
            b = os.path.join(HERE, '..', 'build', b + '.bin')
            if os.path.exists(b):
                todo.append((os.path.basename(b)[:-4], open(b, 'rb').read(), False))
        made = set()
        for path, mb, hid in todo:
            parts = path.split('/')
            for i in range(1, len(parts)):
                f = ':' + ':'.join(parts[:i])
                if f not in made:
                    h('hmkdir', f)
                    made.add(f)
            src = os.path.join(tmp, 'f.bin')
            open(src, 'wb').write(mb)
            to = ':' + ':'.join(parts)
            h('hcopy', '-m', src, to)
            if hid:
                h('hattrib', '+i', to)
        h('humount')


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    img = os.path.join(OUT, 'Nova Samples.dsk')
    disk(img)
    with open(os.path.join(OUT, 'Nova Samples.img'), 'wb') as f:
        f.write(diskcopy(open(img, 'rb').read(), 'Nova Samples'))
    with open(os.path.join(OUT, 'Nova Samples.img.idump'), 'w') as f:
        f.write('dImgddsk\n')
    for n in BOOKS:
        print('%-36s %5d words, %2d days' % (n, max(v[1] for v in stats[n].values()), len(stats[n])))
    print('%d files in %s' % (len(files), OUT))
