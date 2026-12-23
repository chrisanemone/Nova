#!/usr/bin/env python3
"""Mark a MacBinary file's program as having icons of its own (the Finder's
"bundle" flag), so a Mac that has never seen Nova shows them.

    python3 tools/bundle.py Nova.bin
"""
import binascii, sys

d = bytearray(open(sys.argv[1], 'rb').read())
if d[0] or not 0 < d[1] < 64 or binascii.crc_hqx(bytes(d[:124]), 0) != d[124] << 8 | d[125]:
    sys.exit('not a MacBinary II file: ' + sys.argv[1])
d[73] |= 0x20
d[124:126] = binascii.crc_hqx(bytes(d[:124]), 0).to_bytes(2, 'big')
open(sys.argv[1], 'wb').write(d)
