#!/usr/bin/env python3
"""diag.py PATCH: for each hunk that does not fit, show what the patch expected and what the file has."""
import re, subprocess, sys

patch_path = sys.argv[1]
lines = open(patch_path).read().split('\n')
target = lines[0].split(None, 1)[1].split('\t')[0].strip()
try:
    src = open(target, errors='replace').read().split('\n')
except OSError as e:
    print('cannot open', target, e); sys.exit(0)

hunks = []
cur = None
for l in lines[2:]:
    m = re.match(r'@@ -(\d+),(\d+) \+(\d+),(\d+) @@', l)
    if m:
        cur = {'os': int(m[1]), 'oc': int(m[2]), 'old': []}
        hunks.append(cur)
    elif cur is not None and (l[:1] in (' ', '-')):
        cur['old'].append(l[1:])

out = subprocess.run(['patch', '-p0', '-F0', '--dry-run', '-i', patch_path], capture_output=True, text=True)
print('--- patch output for', target)
print(out.stdout + out.stderr)
failed = sorted({int(x) for x in re.findall(r'Hunk #(\d+) FAILED', out.stdout + out.stderr)})
print('--- failed hunks:', failed)
for n in failed:
    h = hunks[n - 1]
    print('\n================ hunk #%d  (patch expects it near line %d) ================' % (n, h['os']))
    print('THE PATCH EXPECTS THIS (old side):')
    for t in h['old'][:40]:
        print('  | ' + t)
    # find the most distinctive expected line in your file
    cands = sorted({t.strip() for t in h['old'] if len(t.strip()) >= 25}, key=len, reverse=True)[:3]
    shown = set()
    for c in cands:
        hits = [i for i, s in enumerate(src) if s.strip() == c]
        if not hits:
            print('\n(no line in your file equals: %s)' % c[:100])
            continue
        i = hits[0]
        if any(abs(i - s) < 30 for s in shown):
            continue
        shown.add(i)
        a, b = max(0, i - 12), min(len(src), i + 40)
        print('\nYOUR FILE, lines %d-%d (around: %s):' % (a + 1, b, c[:80]))
        for k in range(a, b):
            print('%5d | %s' % (k + 1, src[k]))
    if not shown:
        a, b = max(0, h['os'] - 6), min(len(src), h['os'] + h['oc'] + 6)
        print('\nYOUR FILE at the expected place, lines %d-%d:' % (a + 1, b))
        for k in range(a, b):
            print('%5d | %s' % (k + 1, src[k]))
