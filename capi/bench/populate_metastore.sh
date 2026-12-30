#!/bin/bash
# populate_metastore.sh <duckdb> <hive_ext> <metastore.duckdb> <warehouse>
set -euo pipefail
D=$1; EXT=$2; META=$3; WH=$4
rm -f "$META" "$META.wal"
"$D" -no-agent -unsigned -c "
LOAD '$EXT';
ATTACH '$META' AS lake (TYPE hive);
CREATE SCHEMA lake.bench;
$(for n in 1k 10k 100k; do
  echo "CREATE TABLE lake.bench.p$n (id BIGINT, v DOUBLE, s VARCHAR, part INTEGER) PARTITIONED BY (part) WITH (location = '$WH/p$n', format = 'parquet');"
  echo "CREATE TABLE lake.bench.c$n (id BIGINT, v DOUBLE, s VARCHAR, part INTEGER) PARTITIONED BY (part) WITH (location = '$WH/c$n', format = 'csv', delimiter = ',', header = true);"
done)
"
# partitions straight into the metastore's partitions table (the shape the DuckDB-file backend uses)
"$D" -no-agent "$META" -c "
$(for t in p1k:1000 p10k:10000 p100k:100000 c1k:1000 c10k:10000 c100k:100000; do name=${t%%:*}; n=${t##*:}; rows=$((10000000 / n));
echo "INSERT INTO partitions SELECT 'bench', '$name', p::VARCHAR, [p::VARCHAR], 1798650300000 + p, MAP {'COLUMN_STATS_ACCURATE': '{\"BASIC_STATS\":\"true\"}', 'numRows': '$rows', 'totalSize': '1000'},
  CASE WHEN p % 100 = 7 THEN '$WH/custom/$name/loc_' || p ELSE '$WH/$name/part=' || p END,
  t.input_format, t.output_format, t.serde_lib, t.serde_params, t.cols
  FROM range($n) r(p), (SELECT * FROM tbls WHERE db_name = 'bench' AND tbl_name = '$name') t;"
done)
UPDATE tbls SET parameters = map_concat(parameters, MAP {'COLUMN_STATS_ACCURATE': '{\"BASIC_STATS\":\"true\"}', 'numRows': '10000000', 'totalSize': '1000'}) WHERE db_name = 'bench';
SELECT tbl_name, count(*) FROM partitions GROUP BY ALL ORDER BY ALL;
"
