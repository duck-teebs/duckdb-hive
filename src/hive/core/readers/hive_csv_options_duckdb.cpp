#include "hive/core/readers/hive_csv_options_duckdb.hpp"

#include "duckdb/common/serializer/serializer.hpp"
#include "duckdb/common/serializer/deserializer.hpp"
#include "re2/re2.h"
#include "duckdb/common/types.hpp"

namespace duckdb {

HiveFieldConversion GetFieldConversion(const HiveCSVOptions &options, const LogicalType &type) {
	// the whole type, not the id: an alias of VARCHAR such as JSON keeps its own conversion
	if (type == LogicalType::VARCHAR) {
		return HiveFieldConversion::NONE;
	}
	auto open_csv = options.serde == HiveSerDe::OPEN_CSV;
	if (open_csv && type.id() == LogicalTypeId::BOOLEAN) {
		return HiveFieldConversion::FALSE_UNLESS_TRUE;
	}
	if (open_csv && (type == LogicalType::TIMESTAMP || type == LogicalType::DATE)) {
		return options.null_for_invalid_data ? HiveFieldConversion::TRY_EPOCH : HiveFieldConversion::EPOCH;
	}
	if (type == LogicalType::TIMESTAMP && (!options.timestamp_formats.empty() || options.timestamp_millis)) {
		return HiveFieldConversion::TIMESTAMP_FORMATS;
	}
	return options.null_for_invalid_data ? HiveFieldConversion::TRY_CAST : HiveFieldConversion::CAST;
}

string GetFieldEscapePattern(const HiveCSVOptions &options) {
	return duckdb_re2::RE2::QuoteMeta(options.field_escape) + "([" + duckdb_re2::RE2::QuoteMeta(options.field_escape) +
	       duckdb_re2::RE2::QuoteMeta(options.quote) + "])?";
}

void SerializeCSVOptions(Serializer &serializer, const HiveCSVOptions &options) {
	serializer.WriteProperty(100, "delimiter", options.delimiter);
	serializer.WriteProperty(101, "quote", options.quote);
	serializer.WriteProperty(102, "escape", options.escape);
	serializer.WriteProperty(103, "skip_lines", options.skip_lines);
	serializer.WriteProperty(104, "null_string", options.null_string);
	serializer.WriteProperty(105, "serde_fields", options.serde_fields);
	serializer.WritePropertyWithDefault<bool>(106, "null_for_invalid_data", options.null_for_invalid_data, true);
	serializer.WritePropertyWithDefault<string>(109, "field_escape", options.field_escape, string());
	serializer.WritePropertyWithDefault<vector<string>>(110, "timestamp_formats", options.timestamp_formats);
	serializer.WritePropertyWithDefault<bool>(111, "timestamp_millis", options.timestamp_millis, false);
	serializer.WritePropertyWithDefault<uint8_t>(112, "serde", static_cast<uint8_t>(options.serde),
	                                             static_cast<uint8_t>(HiveSerDe::LAZY_SIMPLE));
}

HiveCSVOptions DeserializeCSVOptions(Deserializer &deserializer) {
	HiveCSVOptions result;
	result.delimiter = deserializer.ReadProperty<string>(100, "delimiter");
	result.quote = deserializer.ReadProperty<string>(101, "quote");
	result.escape = deserializer.ReadProperty<string>(102, "escape");
	result.skip_lines = deserializer.ReadProperty<idx_t>(103, "skip_lines");
	result.null_string = deserializer.ReadProperty<string>(104, "null_string");
	result.serde_fields = deserializer.ReadProperty<bool>(105, "serde_fields");
	result.null_for_invalid_data =
	    deserializer.ReadPropertyWithExplicitDefault<bool>(106, "null_for_invalid_data", true);
	result.field_escape = deserializer.ReadPropertyWithExplicitDefault<string>(109, "field_escape", string());
	result.timestamp_formats = deserializer.ReadPropertyWithDefault<vector<string>>(110, "timestamp_formats");
	result.timestamp_millis = deserializer.ReadPropertyWithExplicitDefault<bool>(111, "timestamp_millis", false);
	result.serde = static_cast<HiveSerDe>(deserializer.ReadPropertyWithExplicitDefault<uint8_t>(
	    112, "serde", static_cast<uint8_t>(HiveSerDe::LAZY_SIMPLE)));
	return result;
}

} // namespace duckdb
