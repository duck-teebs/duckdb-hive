#pragma once

#include "hive/core/readers/hive_json_options.hpp"

namespace duckdb {
class Deserializer;
class Serializer;

void SerializeJSONOptions(Serializer &serializer, const HiveJSONOptions &options);
HiveJSONOptions DeserializeJSONOptions(Deserializer &deserializer);

} // namespace duckdb
