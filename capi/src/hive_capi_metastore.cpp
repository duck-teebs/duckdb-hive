#include "hive_capi.hpp"

#include <map>
#include <mutex>

namespace hive_capi {

using namespace duckdb::cxx;

namespace {

//! The version of a metastore file: its and its WAL's size and modification time
using FileVersion = std::vector<int64_t>;

auto GetFileVersion(const FileSystem &fs, const std::string &path) -> FileVersion {
	FileVersion version;
	for (auto &file : {path, path + ".wal"}) {
		auto metadata = fs.Stat(file);
		auto size = metadata ? metadata->GetSize() : std::nullopt;
		auto last_modified = metadata ? metadata->GetLastModified() : std::nullopt;
		version.push_back(size ? static_cast<int64_t>(*size) : -1);
		version.push_back(last_modified ? last_modified->micros : -1);
	}
	return version;
}

//! A read-only instance per metastore file, reopened when the file changes: a read-only instance does not see writes
//! made after it opened the file
struct MetastoreCache {
	std::mutex lock;
	std::map<std::string, std::pair<FileVersion, std::shared_ptr<Instance>>> instances;
};

auto GetMetastoreCache() -> MetastoreCache & {
	static auto *cache = new MetastoreCache();
	return *cache;
}

auto OpenMetastore(const FileSystem &fs, const std::string &path) -> std::shared_ptr<Instance> {
	auto version = GetFileVersion(fs, path);
	auto &cache = GetMetastoreCache();
	std::lock_guard<std::mutex> guard(cache.lock);
	auto entry = cache.instances.find(path);
	if (entry != cache.instances.end() && entry->second.first == version) {
		return entry->second.second;
	}
	if (entry != cache.instances.end()) {
		cache.instances.erase(entry);
	}
	auto instance = std::make_shared<Instance>(path, StartupOptions().Set("access_mode", "READ_ONLY"));
	cache.instances.emplace(path, std::make_pair(version, instance));
	return instance;
}

auto GetString(const Vector &vector, idx_t row) -> std::optional<std::string> {
	auto view = vector.GetView();
	if (!view.IsValid(row)) {
		return std::nullopt;
	}
	return std::string(view.Data<varchar_t>()[view.SelAt(row)].view());
}

auto ReadColumns(const Value &list) -> std::vector<Column> {
	std::vector<Column> result;
	if (list.IsNull()) {
		return result;
	}
	for (idx_t i = 0; i < list.GetChildCount(); i++) {
		auto column = list.GetChild(i);
		auto name = std::string(column.GetChild(0).Get<varchar_t>().view());
		auto type = std::string(column.GetChild(1).Get<varchar_t>().view());
		result.push_back(Column {Lower(name), HiveTypeToDuckDB(type)});
	}
	return result;
}

auto Split(const std::string &text, char separator) -> std::vector<std::string> {
	std::vector<std::string> result;
	std::string current;
	for (auto c : text) {
		if (c == separator) {
			result.push_back(current);
			current.clear();
		} else {
			current += c;
		}
	}
	result.push_back(current);
	return result;
}

} // namespace

auto ReadMetastoreTable(const FileSystem &fs, const std::string &metastore_path, const std::string &qualified_name)
    -> ScanSpec {
	auto dot = qualified_name.find('.');
	if (dot == std::string::npos || dot == 0 || dot + 1 == qualified_name.size()) {
		throw BinderException(
		    "hive_scan_c_api: with 'metastore', the first argument is the table as 'db.table', not '" + qualified_name +
		    "'");
	}
	auto db_name = Lower(qualified_name.substr(0, dot));
	auto tbl_name = Lower(qualified_name.substr(dot + 1));
	auto instance = OpenMetastore(fs, metastore_path);
	auto connection = instance->Connect();
	auto where = " WHERE db_name = " + QuoteLiteral(db_name) + " AND tbl_name = " + QuoteLiteral(tbl_name);

	ScanSpec spec;
	spec.table_name = qualified_name;
	{
		auto result = connection.Execute(
		    "SELECT cols, partition_keys, location, input_format, serde_lib, serde_params['field.delim'], "
		    "serde_params['serialization.format'], serde_params['serialization.null.format'], "
		    "serde_params['escape.delim'], serde_params['separatorChar'], serde_params['quoteChar'], "
		    "serde_params['escapeChar'], parameters['skip.header.line.count'], parameters['numRows'], "
		    "parameters['COLUMN_STATS_ACCURATE'], tbl_type FROM tbls" +
		    where);
		auto chunk = result.FetchChunk();
		if (!chunk || chunk.GetRowCount() == 0) {
			throw BinderException("hive_scan_c_api: table '" + qualified_name + "' does not exist in metastore '" +
			                      metastore_path + "'");
		}
		auto data_columns = ReadColumns(chunk.GetVector(0).GetValue(0));
		auto key_columns = ReadColumns(chunk.GetVector(1).GetValue(0));
		auto location = GetString(chunk.GetVector(2), 0);
		auto input_format = GetString(chunk.GetVector(3), 0).value_or("");
		auto serde = GetString(chunk.GetVector(4), 0).value_or("");
		auto field_delim = GetString(chunk.GetVector(5), 0);
		auto serialization_format = GetString(chunk.GetVector(6), 0);
		auto null_format = GetString(chunk.GetVector(7), 0);
		auto escape_delim = GetString(chunk.GetVector(8), 0);
		auto separator_char = GetString(chunk.GetVector(9), 0);
		auto quote_char = GetString(chunk.GetVector(10), 0);
		auto escape_char = GetString(chunk.GetVector(11), 0);
		auto skip_header = GetString(chunk.GetVector(12), 0);
		auto num_rows = GetString(chunk.GetVector(13), 0);
		auto stats_accurate = GetString(chunk.GetVector(14), 0);
		auto table_type = GetString(chunk.GetVector(15), 0).value_or("");
		if (table_type == "VIRTUAL_VIEW") {
			throw BinderException("hive_scan_c_api: '" + qualified_name + "' is a view, not a table");
		}
		if (!location) {
			throw BinderException("hive_scan_c_api: table '" + qualified_name + "' has no location");
		}
		spec.root = RTrimSlash(*location);
		spec.columns = data_columns;
		for (auto &key : key_columns) {
			spec.partition_keys.push_back(key.name);
			spec.columns.push_back(key);
		}
		spec.partitioned = !key_columns.empty();
		if (input_format.find("Parquet") != std::string::npos || serde.find("Parquet") != std::string::npos) {
			spec.format = FileFormat::PARQUET;
		} else if (serde.find("JsonSerDe") != std::string::npos) {
			spec.format = FileFormat::JSON;
		} else if (serde.find("OpenCSVSerde") != std::string::npos) {
			spec.format = FileFormat::CSV;
			spec.csv.delimiter = separator_char.value_or(",");
			spec.csv.quote = quote_char.value_or("\"");
			spec.csv.escape = escape_char.value_or("\\");
			// OpenCSVSerde has no NULL: "\n" matches no unquoted field
			spec.csv.null_string = "\n";
			spec.csv.serde_text = true;
		} else if (serde.find("LazySimpleSerDe") != std::string::npos) {
			spec.format = FileFormat::CSV;
			spec.csv.delimiter = field_delim.value_or(serialization_format.value_or("\x01"));
			spec.csv.quote = "";
			spec.csv.escape = escape_delim.value_or("");
			spec.csv.null_string = null_format.value_or("\\N");
			spec.csv.serde_text = true;
		} else {
			throw NotImplementedException("hive_scan_c_api: table '" + qualified_name +
			                              "' has a storage format it does not read (input format '" + input_format +
			                              "', SerDe '" + serde + "')");
		}
		if (skip_header) {
			spec.csv.skip_lines = static_cast<idx_t>(std::stoll(*skip_header));
		}
		if (num_rows && stats_accurate && stats_accurate->find("BASIC_STATS") != std::string::npos) {
			spec.row_count = std::stoll(*num_rows);
		}
	}
	if (!spec.partitioned) {
		return spec;
	}
	// a NULL value is spelled as Hive's default partition; chr(31) cannot appear in a partition value Hive writes
	auto result = connection.Execute(
	    "SELECT array_to_string(list_transform(part_values, lambda v: coalesce(v, '__HIVE_DEFAULT_PARTITION__')), "
	    "chr(31)), location FROM partitions" +
	    where);
	for (auto chunk = result.FetchChunk(); chunk && chunk.GetRowCount() > 0; chunk = result.FetchChunk()) {
		auto values = chunk.GetVector(0);
		auto locations = chunk.GetVector(1);
		for (idx_t row = 0; row < chunk.GetRowCount(); row++) {
			Partition partition;
			for (auto &value : Split(GetString(values, row).value_or(""), '\x1f')) {
				if (value == "__HIVE_DEFAULT_PARTITION__") {
					partition.values.emplace_back(std::nullopt);
				} else {
					partition.values.emplace_back(value);
				}
			}
			if (partition.values.size() != spec.partition_keys.size()) {
				throw InvalidInputException("hive_scan_c_api: a partition of '" + qualified_name + "' has " +
				                            std::to_string(partition.values.size()) + " values for " +
				                            std::to_string(spec.partition_keys.size()) + " partition keys");
			}
			auto location = GetString(locations, row);
			partition.location = location ? RTrimSlash(*location) : "";
			spec.partitions.push_back(std::move(partition));
		}
	}
	return spec;
}

} // namespace hive_capi
