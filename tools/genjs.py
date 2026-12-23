#!/usr/bin/env python3
"""src/js/page.js -> a C array, without its comment lines and indents (it is parsed for each page)."""
import sys, re
t = open(sys.argv[1], encoding='utf-8').read()
t = re.sub(r'\A/\*.*?\*/\n', '', t, flags=re.S)
b = '\n'.join(l.strip() for l in t.split('\n') if not re.fullmatch(r'\s*/\*[^`]*\*/\s*', l)).encode() + b'\0'
with open(sys.argv[2], 'w') as f:
    f.write('#include "gfx.h"\nconst u32 webjs_page_js_len = %d;\nconst char webjs_page_js[] = {\n' % (len(b) - 1))
    for i in range(0, len(b), 24): f.write(','.join(str(x if x < 128 else x - 256) for x in b[i:i+24]) + ',\n')
    f.write('};\n')
