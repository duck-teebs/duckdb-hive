#!/usr/bin/env bash
# Spike Q1/Q2: does read_parquet prune k=v partition directories by a filter (or a join filter) before listing them?
# Counts the directories opened for listing (O_DIRECTORY) and the data files opened, with strace, and shows the
# files read and dynamic filters from EXPLAIN ANALYZE.
set -u
D=$1; WH=$2
T=$WH/p1k
run() {
  local label=$1 sql=$2
  strace -f -e trace=openat -o /tmp/spike_strace.txt "$D" -no-agent -batch -c "$sql" > /tmp/spike_out.txt 2>&1
  local dirs files
  dirs=$(grep "$T" /tmp/spike_strace.txt | grep -v '= -1' | grep -c O_DIRECTORY)
  files=$(grep "$T" /tmp/spike_strace.txt | grep -v '= -1' | grep -v O_DIRECTORY | grep -c '\.parquet"')
  echo "== $label"
  echo "directories listed: $dirs, data files opened: $files"
  "$D" -no-agent -batch -c "EXPLAIN ANALYZE $sql" 2>&1 | grep -E "Total Files Read|Dynamic Filters|File Filters" | sed 's/[│ ]\+/ /g'
}
GLOBS="[$(for p in 0 1 2 3 4 5 6 8 9 10; do printf "'%s/part=%d/*'," "$T" "$p"; done | sed 's/,$//')]"
HT="hive_partitioning := true, hive_types := {'part': 'INTEGER'}"
run "10 per-partition globs, WHERE part = 5" "SELECT count(*) FROM read_parquet($GLOBS, $HT) WHERE part = 5"
run "one glob over the table, WHERE part = 5" "SELECT count(*) FROM read_parquet('$T/*/*.parquet', $HT) WHERE part = 5"
run "10 per-partition globs, JOIN on a temp table holding 5" "CREATE TEMP TABLE k AS SELECT 5 AS p FROM range(3); SELECT count(*) FROM read_parquet($GLOBS, $HT) t JOIN k ON t.part = k.p"
run "10 per-partition globs, part IN (SELECT 5)" "SELECT count(*) FROM read_parquet($GLOBS, $HT) WHERE part IN (SELECT 5)"
run "one glob, JOIN on a temp table holding 5" "CREATE TEMP TABLE k AS SELECT 5 AS p FROM range(3); SELECT count(*) FROM read_parquet('$T/*/*.parquet', $HT) t JOIN k ON t.part = k.p"
