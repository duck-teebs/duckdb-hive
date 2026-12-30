#!/bin/bash
# gen_table.sh <duckdb> <warehouse> <name> <partitions> <format>
# 10M rows spread over <partitions> partitions on key part (INTEGER), one file per partition.
# Every 100th partition (part % 100 = 7) is moved to a custom location <warehouse>/custom/<name>/loc_<part>.
set -euo pipefail
DUCKDB=$1; WH=$2; NAME=$3; N=$4; FMT=$5
TOTAL=10000000
ROWS=$((TOTAL / N))
DIR=$WH/$NAME
rm -rf "$DIR" "$WH/custom/$NAME"; mkdir -p "$DIR" "$WH/custom/$NAME"
BATCH=2000
for ((start=0; start<N; start+=BATCH)); do
  end=$((start+BATCH)); if ((end>N)); then end=$N; fi
  "$DUCKDB" -no-agent -c "SET threads=30; COPY (SELECT (p*$ROWS + i)::BIGINT AS id, ((p*$ROWS+i) % 9973)::DOUBLE / 7 AS v, 'str_' || ((p*$ROWS+i) % 1000) AS s, p::INTEGER AS part
     FROM range($start, $end) t(p), range($ROWS) r(i)) TO '$DIR' (FORMAT $FMT, PARTITION_BY (part), OVERWRITE_OR_IGNORE, FILENAME_PATTERN 'data_{i}', WRITE_PARTITION_COLUMNS false)" >/dev/null
done
# custom locations
for ((p=7; p<N; p+=100)); do mv "$DIR/part=$p" "$WH/custom/$NAME/loc_$p"; done
echo "$NAME: $N partitions, $ROWS rows each, $(find "$DIR" "$WH/custom/$NAME" -type f | wc -l) files"
