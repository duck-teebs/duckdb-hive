#!/usr/bin/env python3
"""Turns bench_raw.jsonl into the markdown tables of the report."""
import json, statistics, sys
from collections import defaultdict

records = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
TABLES = ['p1k', 'p10k', 'p100k', 'c1k', 'c10k', 'c100k']
CONTENDERS = ['cpp_scan', 'capi_scan', 'cpp_catalog', 'capi_meta_files', 'capi_meta_glob']
QUERIES = ['bind', 'count', 'full', 'sel_default', 'sel_custom', 'join']

timing = {(r['mode'], r['table'], r['contender'], r['query']): r for r in records if r['kind'] == 'timing'}
files = {(r['table'], r['contender'], r['query']): r for r in records if r['kind'] == 'files_read'}
listing = {(r['table'], r['contender'], r['query']): r for r in records if r['kind'] == 'listing'}
errors = [r for r in records if r['kind'] == 'error']


def fmt(seconds):
    return f"{seconds * 1000:.0f}" if seconds < 10 else f"{seconds * 1000:,.0f}"


def warm_cell(table, contender, query):
    r = timing.get(('warm', table, contender, query))
    if not r:
        return 'n/a'
    t = r['times']
    rest = t[1:] if len(t) > 1 else t
    return f"{fmt(statistics.median(rest))} ({fmt(min(rest))}–{fmt(max(rest))})"


def cold_cell(table, contender, query):
    r = timing.get(('cold', table, contender, query))
    return fmt(r['times'][0]) if r and r['times'] else 'n/a'


out = []
out.append('Warm: median of runs 2–5 in one process, (min–max), milliseconds. Cold: the one run in a fresh process.\n')
for table in TABLES:
    if not any(k[1] == table for k in timing):
        continue
    out.append(f"\n#### {table}\n")
    out.append('| contender | ' + ' | '.join(f"{q} warm" for q in QUERIES) + ' | bind cold | sel_default cold |')
    out.append('|' + '---|' * (len(QUERIES) + 3))
    for c in CONTENDERS:
        out.append(f"| {c} | " + ' | '.join(warm_cell(table, c, q) for q in QUERIES) +
                   f" | {cold_cell(table, c, 'bind')} | {cold_cell(table, c, 'sel_default')} |")

out.append('\n### Estimated cardinality (EXPLAIN), true values 10,000,000 rows and 10,000,000 / partitions for part=42 (10,000 / 1,000 / 100)\n')
out.append('| table | ' + ' | '.join(f"{c} all / part=42" for c in CONTENDERS) + ' |')
out.append('|' + '---|' * (len(CONTENDERS) + 1))
for table in TABLES:
    cells = []
    for c in CONTENDERS:
        a = timing.get(('warm', table, c, 'bind'), {}).get('estimate')
        s = timing.get(('warm', table, c, 'stats_sel'), {}).get('estimate')
        cells.append(f"{a} / {s}")
    out.append(f"| {table} | " + ' | '.join(cells) + ' |')

out.append('\n### Pruning: files read (EXPLAIN ANALYZE) and directories listed / data files opened (strace)\n')
out.append('| table | contender | files read part=42 | part=107 | join (42,107) | dirs listed part=42 | files opened part=42 | dirs listed join | files opened join |')
out.append('|---|---|---|---|---|---|---|---|---|')
for table in TABLES:
    for c in CONTENDERS:
        f = [files.get((table, c, q), {}).get('total_files_read', 'n/a') for q in ('sel_default', 'sel_custom', 'join')]
        l1 = listing.get((table, c, 'sel_default'), {})
        l2 = listing.get((table, c, 'join'), {})
        if not any(x != 'n/a' for x in f) and not l1:
            continue
        out.append(f"| {table} | {c} | {f[0]} | {f[1]} | {f[2]} | {l1.get('directories_listed', 'n/a')} | "
                   f"{l1.get('data_files_opened', 'n/a')} | {l2.get('directories_listed', 'n/a')} | {l2.get('data_files_opened', 'n/a')} |")

# the contenders must agree
mismatches = []
for table in TABLES:
    for q in ['count', 'full', 'sel_default', 'sel_custom', 'join']:
        results = {c: timing.get(('warm', table, c, q), {}).get('result') for c in CONTENDERS}
        present = {c: r for c, r in results.items() if r is not None}
        normalized = {c: ','.join(x if '.' not in x else f"{float(x):.4f}" for x in r.split(',')) for c, r in present.items()}
        if len(set(normalized.values())) > 1:
            mismatches.append((table, q, present))
out.append('\n### Result check\n')
out.append('All contenders return the same results.' if not mismatches else
           '\n'.join(f"- MISMATCH {t} {q}: {r}" for t, q, r in mismatches))
if errors:
    out.append('\n### Errors\n')
    for e in errors:
        out.append(f"- {e['mode']} {e['table']} {e['contender']} {e.get('query', '')}: `{e['stderr'].strip().splitlines()[-1] if e['stderr'].strip() else ''}`")
print('\n'.join(out))
