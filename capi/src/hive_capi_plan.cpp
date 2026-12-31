#include "hive_capi.hpp"

namespace hive_capi {

using namespace duckdb::cxx;

namespace {

//! The files of a directory, without the hidden ones
constexpr const char *HIDDEN_FILE_GLOB = "[!_.]*";
//! The hive extension's default hive_csv_max_line_size
constexpr const char *CSV_MAX_LINE_SIZE = "8000000";

//! Hive and Spark skip files and directories whose name starts with '_' or '.' (_SUCCESS, .crc, _temporary)
bool IsHiddenName(const std::string &name) {
	return !name.empty() && (name[0] == '_' || name[0] == '.');
}

void ListDirectory(const FileSystem &fs, const std::string &directory, int64_t partition, std::vector<FileEntry> &out) {
	std::optional<FileListing> listing;
	try {
		listing.emplace(fs.List(directory));
	} catch (Exception &) {
		// a partition whose directory is gone reads as empty, as in Hive
		return;
	}
	auto count = listing->GetEntryCount();
	for (idx_t i = 0; i < count; i++) {
		auto name = listing->GetEntryPath(i);
		if (IsHiddenName(name)) {
			continue;
		}
		auto path = JoinPath(directory, name);
		auto type = listing->GetEntryType(i);
		if (type == FileType::DIRECTORY) {
			ListDirectory(fs, path, partition, out);
			continue;
		}
		auto metadata = listing->GetEntryMetadata(i);
		FileEntry entry;
		entry.path = std::move(path);
		entry.size = metadata.GetSize();
		auto last_modified = metadata.GetLastModified();
		if (last_modified) {
			entry.last_modified_micros = last_modified->micros;
		}
		if (entry.size && *entry.size == 0) {
			continue;
		}
		entry.partition = partition;
		out.push_back(std::move(entry));
	}
}

const char *ReaderFunction(FileFormat format) {
	switch (format) {
	case FileFormat::PARQUET:
		return "read_parquet";
	case FileFormat::CSV:
		return "read_csv";
	case FileFormat::JSON:
		return "read_json";
	}
	return "read_parquet";
}

bool IsPartitionKey(const ScanSpec &spec, const std::string &name, idx_t &key_index) {
	for (idx_t k = 0; k < spec.partition_keys.size(); k++) {
		if (EqualsIgnoreCase(spec.partition_keys[k], name)) {
			key_index = k;
			return true;
		}
	}
	return false;
}

std::string ReaderOptions(const ScanSpec &spec, idx_t branch) {
	std::string options;
	auto add = [&](const std::string &name, const std::string &value) {
		options += ", " + name + " := " + value;
	};
	std::string columns;
	for (auto &column : spec.columns) {
		idx_t key_index;
		if (IsPartitionKey(spec, column.name, key_index)) {
			continue;
		}
		if (!columns.empty()) {
			columns += ", ";
		}
		switch (spec.format) {
		case FileFormat::PARQUET:
			// by name, a column missing from a file reads as NULL: Hive's schema evolution
			columns += QuoteLiteral(column.name) + ": {name: " + QuoteLiteral(column.name) +
			           ", type: " + QuoteLiteral(column.type) + ", default_value: NULL}";
			break;
		case FileFormat::CSV:
			columns += QuoteLiteral(column.name) + ": " + QuoteLiteral(spec.csv.serde_text ? "VARCHAR" : column.type);
			break;
		case FileFormat::JSON:
			columns += QuoteLiteral(column.name) + ": " + QuoteLiteral(column.type);
			break;
		}
	}
	switch (spec.format) {
	case FileFormat::PARQUET:
		add("schema", "MAP {" + columns + "}");
		break;
	case FileFormat::CSV:
		add("columns", "{" + columns + "}");
		add("auto_detect", "false");
		add("header", "false");
		add("skip", std::to_string(spec.csv.skip_lines));
		add("delim", QuoteLiteral(spec.csv.delimiter));
		add("quote", QuoteLiteral(spec.csv.quote));
		add("escape", QuoteLiteral(spec.csv.escape));
		add("nullstr", QuoteLiteral(spec.csv.null_string));
		add("allow_quoted_nulls", "false");
		add("max_line_size", CSV_MAX_LINE_SIZE);
		if (spec.csv.serde_text) {
			add("null_padding", "true");
			add("new_line", "['\\n', '\\r', '\\r\\n']");
			add("column_count_mismatch", "'pad_and_truncate'");
			add("escape_mode", "'anywhere'");
			add("unescaped_quote", "'ignore'");
			add("unterminated_quote", "'value'");
		}
		if (spec.csv.parallel) {
			add("parallel", *spec.csv.parallel ? "true" : "false");
		}
		break;
	case FileFormat::JSON:
		add("columns", "{" + columns + "}");
		add("format", "'newline_delimited'");
		if (spec.ignore_errors) {
			add("ignore_errors", "true");
		}
		break;
	}
	if (branch == 0 && spec.partitioned) {
		std::string hive_types;
		for (auto &key : spec.partition_keys) {
			for (auto &column : spec.columns) {
				if (EqualsIgnoreCase(column.name, key)) {
					if (!hive_types.empty()) {
						hive_types += ", ";
					}
					hive_types += QuoteLiteral(key) + ": " + QuoteLiteral(column.type);
				}
			}
		}
		add("hive_partitioning", "true");
		add("hive_types", "{" + hive_types + "}");
	} else {
		add("hive_partitioning", "false");
	}
	if (branch == 1) {
		add("filename", "'__hive_capi_file'");
	}
	return options;
}

std::string BranchSQL(const ScanPlan &plan, const std::string &plan_id, idx_t branch) {
	auto &spec = plan.spec;
	std::string projection;
	for (auto &column : spec.columns) {
		if (!projection.empty()) {
			projection += ", ";
		}
		auto name = QuoteIdentifier(column.name);
		idx_t key_index;
		if (IsPartitionKey(spec, column.name, key_index)) {
			if (branch == 0) {
				projection += name;
			} else {
				projection += "TRY_CAST(__hive_capi_value(" + QuoteLiteral(plan_id) + ", __hive_capi_file, " +
				              std::to_string(key_index) + ") AS " + column.type + ") AS " + name;
			}
		} else if (spec.format == FileFormat::CSV && spec.csv.serde_text) {
			projection += "TRY_CAST(" + name + " AS " + column.type + ") AS " + name;
		} else {
			projection += name;
		}
	}
	auto list_function = spec.listing == ListingMode::FILES ? "__hive_capi_files" : "__hive_capi_globs";
	return "SELECT " + projection + " FROM " + ReaderFunction(spec.format) + "(" + list_function + "(" +
	       QuoteLiteral(plan_id) + ", " + std::to_string(branch) + ")" + ReaderOptions(spec, branch) + ")";
}

} // namespace

auto BuildPlan(Context &context, ScanSpec spec) -> std::shared_ptr<ScanPlan> {
	auto plan = std::make_shared<ScanPlan>();
	auto fs = context.GetFileSystem();
	if (!spec.partitioned) {
		if (spec.listing == ListingMode::FILES) {
			ListDirectory(fs, spec.root, -1, plan->files[1]);
		} else {
			plan->globs[1].push_back(JoinPath(spec.root, HIDDEN_FILE_GLOB));
		}
		plan->spec = std::move(spec);
		return plan;
	}
	for (idx_t p = 0; p < spec.partitions.size(); p++) {
		auto &partition = spec.partitions[p];
		auto default_location = JoinPath(spec.root, HivePartitionDirectory(spec.partition_keys, partition.values));
		if (partition.location.empty()) {
			partition.location = default_location;
		}
		partition.default_location = partition.location == default_location;
		idx_t branch = partition.default_location ? 0 : 1;
		if (spec.listing == ListingMode::FILES) {
			auto start = plan->files[branch].size();
			ListDirectory(fs, partition.location, static_cast<int64_t>(p), plan->files[branch]);
			if (branch == 1) {
				for (auto i = start; i < plan->files[branch].size(); i++) {
					plan->partition_of_file.emplace(plan->files[branch][i].path, p);
				}
			}
		} else {
			plan->globs[branch].push_back(JoinPath(partition.location, HIDDEN_FILE_GLOB));
		}
	}
	if (spec.listing == ListingMode::GLOB && !plan->globs[1].empty()) {
		// the custom branch maps files to partitions by directory, as the files are only known to read_x
		for (idx_t p = 0; p < spec.partitions.size(); p++) {
			if (!spec.partitions[p].default_location) {
				plan->partition_of_file.emplace(spec.partitions[p].location, p);
			}
		}
	}
	plan->spec = std::move(spec);
	return plan;
}

auto GenerateSQL(const ScanPlan &plan, const std::string &plan_id) -> std::string {
	std::string sql;
	for (idx_t branch = 0; branch < 2; branch++) {
		auto has_input =
		    plan.spec.listing == ListingMode::FILES ? !plan.files[branch].empty() : !plan.globs[branch].empty();
		if (!has_input) {
			continue;
		}
		if (!sql.empty()) {
			sql += " UNION ALL ";
		}
		sql += BranchSQL(plan, plan_id, branch);
	}
	if (sql.empty()) {
		// no file to read: an empty result of the table's columns
		std::string projection;
		for (auto &column : plan.spec.columns) {
			if (!projection.empty()) {
				projection += ", ";
			}
			projection += "CAST(NULL AS " + column.type + ") AS " + QuoteIdentifier(column.name);
		}
		sql = "SELECT " + projection + " LIMIT 0";
	}
	return sql;
}

} // namespace hive_capi
