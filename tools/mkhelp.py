#!/usr/bin/env python3
"""Turns src/help.md, Nova's guide, into a Rez resource ('NOhp' 128) that
Nova opens as Help > Nova Help. The text stays UTF-8: Nova converts it on the
way in, as it does a book's file. CMake runs this at every build where
help.md changed.
Usage: mkhelp.py help.md > help.r
"""
import sys
d = open(sys.argv[1], 'rb').read()
print("/* made by tools/mkhelp.py from src/help.md: don't edit */\n")
print("data 'NOhp' (128, \"Nova Help\", purgeable) {")
for k in range(0, len(d), 32):
    print('\t$"%s"' % d[k:k+32].hex().upper())
print("};")
