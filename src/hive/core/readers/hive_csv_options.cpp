#include "hive/core/readers/hive_csv_options.hpp"

namespace HIVE_NAMESPACE {

bool HiveCSVOptions::operator==(const HiveCSVOptions &other) const {
	return delimiter == other.delimiter && quote == other.quote && escape == other.escape &&
	       skip_lines == other.skip_lines && null_string == other.null_string && serde_fields == other.serde_fields &&
	       null_for_invalid_data == other.null_for_invalid_data && serde == other.serde &&
	       field_escape == other.field_escape && timestamp_formats == other.timestamp_formats &&
	       timestamp_millis == other.timestamp_millis;
}

bool HiveCSVOptions::operator!=(const HiveCSVOptions &other) const {
	return !(*this == other);
}

} // namespace HIVE_NAMESPACE
