#!/usr/bin/env python3
"""check_doc.py DOC HEADER EXAMPLE: the code blocks of the framework document must be in the library word for word.

The definitions of 2.1 (header, range) and 5.2 (image head) must appear in HEADER, the example image of 5.2 in EXAMPLE.
Lines that only open or close the namespace, and #include lines, are not compared.
"""
import re
import sys


def blocks(path):
    out, cur = [], None
    for line in open(path, encoding="utf-8").read().split("\n"):
        if line.startswith("```"):
            if cur is None:
                cur = [] if line.strip() == "```cpp" else False
            else:
                if cur is not False:
                    out.append(cur)
                cur = None
        elif cur not in (None, False):
            cur.append(line)
    return out


def body(lines):
    keep = [l for l in lines if not re.match(r"\s*(#include\b|namespace bus \{|\}\s*// namespace bus)", l)]
    return "\n".join(keep).strip()


def main():
    doc, header, example = sys.argv[1:4]
    texts = {header: open(header, encoding="utf-8").read(), example: open(example, encoding="utf-8").read()}
    found = blocks(doc)
    if len(found) != 3:
        print(f"    [UNEXPECTED] the document has {len(found)} cpp blocks, 3 are expected")
        return 1
    bad = 0
    for number, (lines, where) in enumerate(zip(found, (header, header, example)), 1):
        # every paragraph (blank-line separated definition) of the block must be in the file as it is
        missing = [p for p in re.split(r"\n\s*\n", body(lines)) if p.strip() and p.strip() not in texts[where]]
        if missing:
            bad = 1
            print(f"    [UNEXPECTED] block {number} of the document differs from {where}:")
            print("        " + missing[0].strip().split("\n")[0])
        else:
            print(f"    [ok]         block {number} of the document is in {where.split('/')[-1]} word for word")
    return bad


sys.exit(main())
