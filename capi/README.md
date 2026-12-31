# hive_capi

`hive_scan_c_api`: the hive extension's `hive_scan`, written against DuckDB's C++ API wrapper
(`duckdb/tools/cpp/duckdb_cpp.hpp`, over the unstable C API v2) and nothing else of the engine. It is a separate
extension that loads next to `hive`.

```sql
-- as hive_scan: the schema and partitions are given
FROM hive_scan_c_api('s3://bucket/t', schema := {id: 'BIGINT', dt: 'VARCHAR'},
                     partitions := [{dt: '2026-01-01'}, {dt: '2026-01-02', location: 's3://other/place'}]);
-- or from a metastore kept in a DuckDB file (the hive extension's ATTACH 'meta.duckdb' (TYPE hive))
FROM hive_scan_c_api('db.t', metastore := 'meta.duckdb');
```

Arguments: `root`, then `schema`, `partition_keys`, `partitions`, `format` (`parquet`, `csv`, `json`), `delim`,
`quote`, `escape`, `header`, `nullstr`, `ignore_errors` as in `hive_scan`; `parallel` (read_csv's, `false` reads
SerDe CSV files with quoted line breaks, as `SET hive_csv_parallel = false` does for the hive extension); `metastore` (a DuckDB-file metastore, the
first argument is then `'db.table'`), and `listing`: `'files'` (default, the extension lists the partition
directories and hands read_x the files with their size and modification time) or `'glob'` (read_x gets one glob per
partition directory).

## How it works

The C API has no table function that replaces itself by another one at bind time, so `hive_scan_c_api` is a table
macro:

```sql
SELECT * FROM query(__hive_capi_plan(root, schema, ...))
```

`__hive_capi_plan` is a scalar function whose bind does the work, on constant arguments: it reads the table from the
metastore if there is one, sorts the partitions into those at their Hive-escaped `<root>/k=v` location and those
elsewhere, lists their files, registers the result in a process-wide registry under an id and returns a query such as

```sql
SELECT id, v, part FROM read_parquet(__hive_capi_files('p0', 0), schema := MAP {...}, hive_partitioning := true,
                                     hive_types := {'part': 'INTEGER'})
UNION ALL
SELECT id, v, TRY_CAST(__hive_capi_value('p0', __hive_capi_file, 0) AS INTEGER) AS part
FROM read_parquet(__hive_capi_files('p0', 1), schema := MAP {...}, hive_partitioning := false,
                  filename := '__hive_capi_file')
```

`__hive_capi_files` / `__hive_capi_globs` return the file lists of the plan (file structs with `file_size` and
`last_modified`, or globs), `__hive_capi_value` maps a file of a custom location to its partition value. Filters on a
partition column prune files in both branches; join filters only in the first.

The benchmark scripts that compare it with `hive_scan` and the Hive catalog are in `bench/`.

## Tests

`test/sql/capi/` (run with the repo's test runner; the `hive_capi` extension has to be linked in, see
`extension_config.cmake`).
