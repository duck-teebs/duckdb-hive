#!/usr/bin/env python3
"""Spike Q4: how long binding a view over read_parquet takes with an explicit list of 10k / 100k files.

For each dataset: a literal list of every file below the default k=v locations, as a view; then the same through a
glob. Each variant runs in a fresh process, RUNS times; the shell's .timer reports each statement."""
import os, re, subprocess, sys, json

DUCKDB = sys.argv[1]
WH = sys.argv[2]
OUT = sys.argv[3]
RUNS = 5

def files_of(table):
    root = os.path.join(WH, table)
    result = []
    for d in sorted(os.listdir(root)):
        for f in sorted(os.listdir(os.path.join(root, d))):
            result.append(os.path.join(root, d, f))
    return result

def timed(sql_lines):
    script = '.timer on\n' + '\n'.join(sql_lines) + '\n'
    r = subprocess.run([DUCKDB, '-no-agent', '-batch'], input=script, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(r.stderr[-2000:])
    return [float(x) for x in re.findall(r'Run Time \(s\): real ([0-9.]+)', r.stdout)]

results = []
for table in ['p10k', 'p100k']:
    files = files_of(table)
    literal = '[' + ', '.join("'" + f + "'" for f in files) + ']'
    glob = "'" + os.path.join(WH, table, '*', '*.parquet') + "'"
    for variant, arg in [('literal_list', literal), ('glob', glob)]:
        read = f"read_parquet({arg}, hive_partitioning := true, hive_types := {{'part': 'INTEGER'}})"
        for run in range(RUNS):
            t = timed([
                f"CREATE VIEW v AS SELECT * FROM {read};",
                "EXPLAIN SELECT * FROM v;",
                "EXPLAIN SELECT * FROM v;",
                "SELECT count(*) FROM v WHERE part = 42;",
            ])
            row = dict(table=table, variant=variant, files=len(files), sql_bytes=len(read), run=run,
                       create_view_s=t[0], first_bind_s=t[1], second_bind_s=t[2], selective_query_s=t[3])
            print(json.dumps(row), flush=True)
            results.append(row)
with open(OUT, 'w') as f:
    json.dump(results, f, indent=1)
