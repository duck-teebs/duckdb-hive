#!/usr/bin/env python3
"""Benchmarks hive_scan_c_api against the hive extension's hive_scan and Hive catalog on the same tables.

Contenders, per table of the metastore:
  cpp_scan         hive_scan(root, schema, partitions := <from the metastore>)             C++ hive extension
  capi_scan        hive_scan_c_api(root, schema, partitions := <from the metastore>)       C-API extension
  cpp_catalog      lake.bench.<t> after ATTACH '<meta>' AS lake (TYPE hive, READ_ONLY)     C++ hive extension
  capi_meta_files  hive_scan_c_api('bench.<t>', metastore := '<meta>')                     C-API, lists the files
  capi_meta_glob   hive_scan_c_api('bench.<t>', metastore := '<meta>', listing := 'glob')  C-API, read_x globs

Warm: one process per (table, contender) runs every query RUNS times in a row. Cold: one fresh process per
(table, contender, query) runs the query once after the setup. Times are the shell's .timer wall clock per statement.
Every line of output is one JSON record; the query results are kept to check that the contenders agree."""
import json, os, re, subprocess, sys, time

DUCKDB, WH, META, OUT = sys.argv[1:5]
TABLES = sys.argv[5].split(',') if len(sys.argv) > 5 else ['p1k', 'c1k', 'p10k', 'c10k', 'p100k', 'c100k']
CONTENDERS = sys.argv[6].split(',') if len(sys.argv) > 6 else ['cpp_scan', 'capi_scan', 'cpp_catalog',
                                                                 'capi_meta_files', 'capi_meta_glob']
RUNS = 5
SCHEMA = "{id: 'BIGINT', v: 'DOUBLE', s: 'VARCHAR', part: 'INTEGER'}"

QUERIES = [
    ('bind', "EXPLAIN SELECT * FROM {X}"),
    ('count', "SELECT count(*) FROM {X}"),
    ('full', "SELECT sum(id), sum(v), count(s), count(DISTINCT part) FROM {X}"),
    ('sel_default', "SELECT count(*), sum(id) FROM {X} WHERE part = 42"),
    ('sel_custom', "SELECT count(*), sum(id) FROM {X} WHERE part = 107"),
    ('join', "SELECT count(*), sum(t.id) FROM {X} t JOIN bench_keys k ON t.part = k.p"),
    ('stats_sel', "EXPLAIN SELECT * FROM {X} WHERE part = 42"),
]


def setup_and_from(table, contender):
    fmt = 'csv' if table.startswith('c') else 'parquet'
    root = os.path.join(WH, table)
    setup = ["SET VARIABLE bench_dummy = 1;",
             "CREATE TEMP TABLE bench_keys AS SELECT 42 AS p UNION ALL SELECT 107;"]
    if contender in ('cpp_scan', 'capi_scan'):
        setup += [f"ATTACH '{META}' AS m (READ_ONLY);",
                  "SET VARIABLE parts = (SELECT list({'part': part_values[1]::INTEGER, 'location': location} "
                  f"ORDER BY part_values[1]::INTEGER) FROM m.partitions WHERE db_name = 'bench' AND tbl_name = '{table}');",
                  "DETACH m;"]
        fn = 'hive_scan' if contender == 'cpp_scan' else 'hive_scan_c_api'
        opts = ", format := 'csv', header := true, delim := ','" if fmt == 'csv' else ''
        x = f"{fn}('{root}', schema := {SCHEMA}, partitions := getvariable('parts'){opts})"
    elif contender == 'cpp_catalog':
        setup += [f"ATTACH '{META}' AS lake (TYPE hive, READ_ONLY);"]
        x = f"lake.bench.{table}"
    elif contender == 'capi_meta_files':
        x = f"hive_scan_c_api('bench.{table}', metastore := '{META}')"
    elif contender == 'capi_meta_glob':
        x = f"hive_scan_c_api('bench.{table}', metastore := '{META}', listing := 'glob')"
    else:
        raise ValueError(contender)
    return setup, x


def run_script(lines, timeout=3600):
    script = '\n'.join(['.timer off'] + lines) + '\n'
    started = time.time()
    r = subprocess.run([DUCKDB, '-no-agent', '-batch', '-csv', '-noheader'], input=script, capture_output=True,
                       text=True, timeout=timeout)
    return r, time.time() - started


def parse_runs(stdout, n):
    """Splits the output into the result text and the time of each timed statement, in order."""
    times = [float(t) for t in re.findall(r'Run Time \(s\): real ([0-9.]+)', stdout)]
    results = re.split(r'Run Time \(s\): real [^\n]*\n', stdout)
    return times[:n], [r.strip() for r in results[:n]]


def explain_estimate(text):
    # the estimated cardinality of the root of the physical plan
    m = re.search(r'~([0-9,.]+[KMB]?) rows', text)
    return m.group(1) if m else None


def emit(record):
    line = json.dumps(record)
    print(line, flush=True)
    with open(OUT, 'a') as f:
        f.write(line + '\n')


def warm(table, contender):
    setup, x = setup_and_from(table, contender)
    lines = list(setup)
    for name, q in QUERIES:
        for _ in range(RUNS):
            lines += ['.timer on', q.format(X=x) + ';', '.timer off']
    r, wall = run_script(lines)
    if r.returncode != 0:
        emit(dict(kind='error', mode='warm', table=table, contender=contender, stderr=r.stderr[-1500:]))
        return
    times, results = parse_runs(r.stdout, len(QUERIES) * RUNS)
    for qi, (name, _) in enumerate(QUERIES):
        t = times[qi * RUNS:(qi + 1) * RUNS]
        res = results[qi * RUNS]
        rec = dict(kind='timing', mode='warm', table=table, contender=contender, query=name, times=t)
        if name in ('bind', 'stats_sel'):
            rec['estimate'] = explain_estimate(res)
        else:
            rec['result'] = res.splitlines()[-1] if res else None
        emit(rec)


def cold(table, contender):
    setup, x = setup_and_from(table, contender)
    for name, q in QUERIES:
        r, wall = run_script(setup + ['.timer on', q.format(X=x) + ';'])
        if r.returncode != 0:
            emit(dict(kind='error', mode='cold', table=table, contender=contender, query=name,
                      stderr=r.stderr[-1500:]))
            continue
        times, results = parse_runs(r.stdout, 1)
        emit(dict(kind='timing', mode='cold', table=table, contender=contender, query=name, times=times,
                  process_wall=round(wall, 3)))


def files_read(table, contender):
    """EXPLAIN ANALYZE of the pruning queries: how many files each scan read."""
    setup, x = setup_and_from(table, contender)
    for name, q in QUERIES:
        if name not in ('sel_default', 'sel_custom', 'join'):
            continue
        r, _ = run_script(setup + ['EXPLAIN ANALYZE ' + q.format(X=x) + ';'])
        counts = [int(c) for c in re.findall(r'Total Files Read: ([0-9]+)', r.stdout)]
        emit(dict(kind='files_read', table=table, contender=contender, query=name, total_files_read=sum(counts),
                  per_scan=counts, error=None if r.returncode == 0 else r.stderr[-500:]))


def listings(table, contender):
    """strace: the directories each pruning query lists (opens with O_DIRECTORY) and the files it opens."""
    setup, x = setup_and_from(table, contender)
    for name in ('sel_default', 'join'):
        q = dict(QUERIES)[name]
        script = '\n'.join(setup + [q.format(X=x) + ';']) + '\n'
        r = subprocess.run(['strace', '-f', '-e', 'trace=openat', '-o', '/tmp/bench_strace.txt', DUCKDB, '-no-agent',
                            '-batch'], input=script, capture_output=True, text=True, timeout=3600)
        dirs = files = 0
        with open('/tmp/bench_strace.txt') as f:
            for line in f:
                if WH not in line or '= -1' in line:
                    continue
                if 'O_DIRECTORY' in line:
                    dirs += 1
                elif re.search(r'\.(parquet|csv)"', line):
                    files += 1
        emit(dict(kind='listing', table=table, contender=contender, query=name, directories_listed=dirs,
                  data_files_opened=files, error=None if r.returncode == 0 else r.stderr[-500:]))


if __name__ == '__main__':
    phase = os.environ.get('BENCH_PHASE', 'warm,cold,files,listing').split(',')
    for table in TABLES:
        for contender in CONTENDERS:
            if 'warm' in phase:
                warm(table, contender)
            if 'cold' in phase:
                cold(table, contender)
            if 'files' in phase:
                files_read(table, contender)
            if 'listing' in phase:
                listings(table, contender)
