#pragma once

#include "hive/core/readers/hive_csv_options.hpp"

#include "duckdb/common/string.hpp"

namespace duckdb {
class Deserializer;
class Serializer;
struct LogicalType;

//! With serde_fields: how a field becomes a value of a column of 'type', in the scan and in its reader call
HiveFieldConversion GetFieldConversion(const HiveCSVOptions &options, const LogicalType &type);
//! The regexp_replace pattern that drops field_escape from a field's text, with '\1' the character it escapes
string GetFieldEscapePattern(const HiveCSVOptions &options);
void SerializeCSVOptions(Serializer &serializer, const HiveCSVOptions &options);
HiveCSVOptions DeserializeCSVOptions(Deserializer &deserializer);

} // namespace duckdb
