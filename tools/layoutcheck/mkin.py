import random, sys
r = random.Random(int(sys.argv[1]))
nl = ["\r", "\n", "\r\n", "\n\n", "\r\r", "\r\n\r\n", "\n \n", "\t\n"]
atoms = ["word", " ", "  ", "\t", "\x01", "\x7f", "\xd2", "# ", "## ", "> ", "- ", "* ", "1. ", "***", "* * *", "---", "   ", "    indented", "x", "--", "_"]
out = []
for _ in range(20000):
    out.append("".join(r.choice(atoms) for _ in range(r.randint(0, 12))))
    out.append(r.choice(nl))
sys.stdout.buffer.write("".join(out).encode("latin-1"))
