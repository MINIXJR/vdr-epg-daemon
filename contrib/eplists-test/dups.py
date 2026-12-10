#!/usr/bin/python3 -I
# usage: dups.py <data-dir>
# Count episode titles that occur more than once per file after epgd's
# prepareCompressed() (uppercase, remove " TEIL ", "(TEIL ", " FOLGE ",
# keep A-Z, 0-9, umlauts, sz only). Lines with comment '#alternative' count too.
import os, re, sys, collections
keep = set("ABCDEFGHIJKLMNOPQRSTUVWXYZßÖÄÜöäü0123456789")
def comp(s):
    s = s.upper()
    for w in (" TEIL ", "(TEIL ", " FOLGE "):
        s = s.replace(w, "")
    return "".join(c for c in s if c in keep)
d = sys.argv[1]; files = 0; dupfiles = 0; duplines = 0; ex = []
for fn in sorted(os.listdir(d)):
    c = collections.defaultdict(list)
    for line in open(os.path.join(d, fn), encoding="utf-8", errors="replace"):
        if not re.match(r"^\d\d\t", line): continue
        f = line.rstrip("\n").split("\t")
        if len(f) < 4 or f[3].strip() in ("", "n.n."): continue
        c[comp(f[3])].append((f[0], f[1], f[3]))
    files += 1
    d2 = {k: v for k, v in c.items() if k and len(v) > 1}
    if d2:
        dupfiles += 1; duplines += sum(len(v) - 1 for v in d2.values())
        if fn == "Weissensee" or len(ex) < 6: ex.append((fn, list(d2.values())[:2]))
print("files", files, "files with duplicate titles", dupfiles, "rows lost", duplines)
for e in ex: print(e)
