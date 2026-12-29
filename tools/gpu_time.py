"""Summarise GPU pass timings written by src/harness/gpu_time.cpp.
usage: python tools/gpu_time.py <csv>"""
import csv
import math
import statistics
import sys

NESTED = {'occlusion', 'shadow_depths'}


def summarise(rows, cols, total_col, title):
    n = len(rows)
    if not n:
        return
    order = sorted(range(n), key=lambda i: rows[i][total_col], reverse=True)
    k = max(1, math.ceil(n * 0.05))
    slow_idx = order[:k]

    total_sum = sum(r[total_col] for r in rows)
    slow_total_mean = sum(rows[i][total_col] for i in slow_idx) / k

    print(f'\n{title} ({n} {"frame" if n == 1 else "frames"}, slowest 5% = {k} {"frame" if k == 1 else "frames"})')
    print(f'  {"pass":<16} {"median us":>10} {"slow 5% us":>11} {"share":>8} {"slow 5% share":>14}')
    for c in cols:
        vals = [r[c] for r in rows]
        med = statistics.median(vals)
        slow_mean = sum(rows[i][c] for i in slow_idx) / k
        share = (100.0 * sum(vals) / total_sum) if total_sum > 0 else 0.0
        slow_share = (100.0 * slow_mean / slow_total_mean) if slow_total_mean > 0 else 0.0
        label = f'  {c}*' if c in NESTED else c
        print(f'  {label:<16} {med:10.1f} {slow_mean:11.1f} {share:7.1f}% {slow_share:13.1f}%')


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: python tools/gpu_time.py <csv>')

    with open(sys.argv[1], newline='', encoding='utf-8') as f:
        reader = csv.DictReader(f)
        if not reader.fieldnames or len(reader.fieldnames) < 3:
            sys.exit('error: csv missing expected columns (at,frame,total,...)')
        cols = reader.fieldnames[2:]
        total_col = 'total' if 'total' in cols else cols[0]
        rows = []
        for raw in reader:
            if None in raw.values() or '' in raw.values():
                continue  # the last line, if the game was closed while writing
            row = {'at': float(raw['at']), 'frame': int(raw['frame'])}
            for c in cols:
                row[c] = float(raw[c])
            rows.append(row)

    if not rows:
        sys.exit('no frames in csv')

    rows.sort(key=lambda r: (r['at'], r['frame']))
    gaps = sum(max(0, b['frame'] - a['frame'] - 1) for a, b in zip(rows, rows[1:]) if b['frame'] > a['frame'])
    t0, t1 = rows[0]['at'], rows[-1]['at']
    print(f'{len(rows)} frames, {t0:.2f}..{t1:.2f} s ({t1 - t0:.2f} s), {gaps} frame gaps')
    print('  * nested: occlusion is inside prepass (when prepass runs); shadow_depths is inside lights / mod_shadows')

    summarise(rows, cols, total_col, 'Overall')

    buckets = {}
    for r in rows:
        b = int((r['at'] - t0) // 2.0)
        buckets.setdefault(b, []).append(r)
    for b in sorted(buckets):
        lo = t0 + b * 2.0
        hi = min(lo + 2.0, t1)
        summarise(buckets[b], cols, total_col, f'{lo:.1f}..{hi:.1f} s')


if __name__ == '__main__':
    main()
