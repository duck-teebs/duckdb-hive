//===----------------------------------------------------------------------===//
//
// hive_capi.hpp
//
// hive_scan_c_api: hive_scan written against DuckDB's C++ API only. The scan is planned at bind time into a query over
// read_parquet / read_csv / read_json; the file lists are handed over through a process-wide registry.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb_cpp.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace hive_capi {

using duckdb::cxx::idx_t;

//! The file struct read_x takes in a list of files
constexpr const char *FILE_STRUCT_TYPE = "STRUCT(filename VARCHAR, file_size UBIGINT, last_modified TIMESTAMP)";

enum class FileFormat : uint8_t { PARQUET, CSV, JSON };

enum class ListingMode : uint8_t {
	//! The extension lists every partition directory and hands read_x the files with their size and mtime
	FILES,
	//! read_x gets one glob per partition directory and lists them itself
	GLOB
};

struct Column {
	std::string name;
	//! A DuckDB type, as SQL spells it
	std::string type;
};

struct Partition {
	//! One per partition key; nullopt is Hive's default partition (a NULL value)
	std::vector<std::optional<std::string>> values;
	std::string location;
	//! The location is <root>/<k>=<v>/..., so read_x can derive the values from the path
	bool default_location = false;
};

struct CsvOptions {
	std::string delimiter = ",";
	std::string quote = "\"";
	std::string escape = "\"";
	idx_t skip_lines = 0;
	std::string null_string;
	//! A SerDe table: fields are read as text and TRY_CAST, short rows padded, extra fields ignored
	bool serde_text = false;
	//! read_csv's parallel, unset for its default
	std::optional<bool> parallel;
};

struct ScanSpec {
	std::string root;
	std::vector<Column> columns;
	std::vector<std::string> partition_keys;
	bool partitioned = false;
	std::vector<Partition> partitions;
	FileFormat format = FileFormat::PARQUET;
	CsvOptions csv;
	bool ignore_errors = false;
	ListingMode listing = ListingMode::FILES;
	//! Where the spec came from, for messages
	std::string table_name;
	//! numRows of the table, when the metastore has accurate basic stats
	std::optional<int64_t> row_count;
};

struct FileEntry {
	std::string path;
	std::optional<idx_t> size;
	std::optional<int64_t> last_modified_micros;
	//! Index into ScanSpec::partitions, or -1 for an unpartitioned table
	int64_t partition = -1;
};

//! What the plan hands from the bind of __hive_capi_plan to the functions in the query it generates
struct ScanPlan {
	ScanSpec spec;
	//! [0]: files below default locations (read with hive_partitioning), [1]: files below custom locations
	std::vector<FileEntry> files[2];
	//! The globs for ListingMode::GLOB, per branch
	std::vector<std::string> globs[2];
	//! For the custom branch: file path -> partition
	std::unordered_map<std::string, idx_t> partition_of_file;
};

class PlanRegistry {
public:
	static auto Get() -> PlanRegistry &;
	auto Add(std::shared_ptr<const ScanPlan> plan) -> std::string;
	auto Find(const std::string &id) -> std::shared_ptr<const ScanPlan>;

private:
	PlanRegistry() = default;
	struct State;
	auto GetState() -> State &;
};

// hive_capi_util.cpp
auto HiveEscapePathName(const std::string &value) -> std::string;
auto HivePartitionDirectory(const std::vector<std::string> &keys, const std::vector<std::optional<std::string>> &values)
    -> std::string;
auto HiveTypeToDuckDB(const std::string &hive_type) -> std::string;
auto QuoteLiteral(const std::string &text) -> std::string;
auto QuoteIdentifier(const std::string &name) -> std::string;
auto Lower(std::string text) -> std::string;
auto EqualsIgnoreCase(const std::string &a, const std::string &b) -> bool;
auto RTrimSlash(std::string path) -> std::string;
auto JoinPath(const std::string &a, const std::string &b) -> std::string;

// hive_capi_metastore.cpp
//! Reads the table `db.tbl` and its partitions from a metastore kept in a DuckDB file
auto ReadMetastoreTable(const duckdb::cxx::FileSystem &fs, const std::string &metastore_path,
                        const std::string &qualified_name) -> ScanSpec;

// hive_capi_plan.cpp
//! Classifies the partitions and lists the files
auto BuildPlan(duckdb::cxx::Context &context, ScanSpec spec) -> std::shared_ptr<ScanPlan>;
//! The query over read_x that scans a registered plan
auto GenerateSQL(const ScanPlan &plan, const std::string &plan_id) -> std::string;

} // namespace hive_capi
