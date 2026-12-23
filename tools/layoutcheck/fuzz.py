import random, sys
r = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 5)
atoms = ["word", "a", "the", "x", " ", " ", " ", "*", "**", "***", "_", "__", "~", "~~", "`", "\\",
         "\\*", "-", "--", "\xd0", "\xd1", "\xd2", "\xd3", "\xc9", "(", ")", "#", ">", "1.", "snake_case",
         "un*frigging*believable", "  ", "longwordlongwordlongwordlongword"]
heads = ["", "", "", "", "# ", "## ", "### ", "#### ", "> ", ">", "- ", "* ", "+ ", "1. ", "12) ", "***", "* * *", "---", "___", "#nospace "]
out = []
for _ in range(6000):
    n = r.randint(0, 120)
    p = r.choice(heads) + "".join(r.choice(atoms) for _ in range(n))
    out.append(p)
sys.stdout.buffer.write("\r\r".join(out).encode("latin-1"))
