# Builds imp.c in the current directory: compares two ImportMarkdown versions.
import re, sys
def extract(path, suffix):
    s = open(path, encoding='latin-1').read()
    a = s.index('static Boolean IsBlank'); b = s.index('static void ReadState')
    body = s[a:b]
    # every function defined there gets the suffix, so both copies link
    names = set(re.findall(r'^(?:static\s+)?[A-Za-z_][\w ]*?[\s*](\w+)\(', body, re.M))
    for name in names:
        body = re.sub(r'\b%s\b' % name, name + suffix, body)
    return body
src = '#include "nova.h"\n' + extract(sys.argv[1], 'Ref') + extract(sys.argv[2], 'Cur') + r'''
#include <stdio.h>
int main(int argc, char **argv)
{
    static unsigned char in[8 << 20], a[8 << 20], b[8 << 20];
    FILE *f = fopen(argv[1], "rb");
    long n = fread(in, 1, sizeof in - 1, f), ma, mb;
    fclose(f);
    in[n] = 13;                         /* the sentinel it needs */
    ma = ImportMarkdownRef(in, n, a, sizeof a);
    mb = ImportMarkdownCur(in, n, b, sizeof b);
    if (ma != mb || memcmp(a, b, ma)) { printf("DIFF %s (%ld vs %ld)\n", argv[1], ma, mb); return 1; }
    printf("same %s (%ld -> %ld)\n", argv[1], n, ma);
    return 0;
}
'''
open('imp.c', 'w', encoding='latin-1').write(src)
