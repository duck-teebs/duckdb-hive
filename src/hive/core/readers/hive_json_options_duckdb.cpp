#include "hive/core/readers/hive_json_options_duckdb.hpp"

#include "duckdb/common/serializer/deserializer.hpp"
#include "duckdb/common/serializer/serializer.hpp"

namespace duckdb {

void SerializeJSONOptions(Serializer &serializer, const HiveJSONOptions &options) {
	serializer.WriteProperty(100, "ignore_errors", options.ignore_errors);
	serializer.WriteProperty(101, "case_insensitive_keys", options.case_insensitive_keys);
}

HiveJSONOptions DeserializeJSONOptions(Deserializer &deserializer) {
	HiveJSONOptions result;
	result.ignore_errors = deserializer.ReadProperty<bool>(100, "ignore_errors");
	result.case_insensitive_keys = deserializer.ReadProperty<bool>(101, "case_insensitive_keys");
	return result;
}

} // namespace duckdb
