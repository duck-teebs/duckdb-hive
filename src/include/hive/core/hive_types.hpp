#pragma once

#include "hive/util/hive_common.hpp"

namespace HIVE_NAMESPACE {

enum class HiveTypeId : uint8_t {
	BOOLEAN,
	TINYINT,
	SMALLINT,
	INTEGER,
	BIGINT,
	FLOAT,
	DOUBLE,
	DECIMAL,
	//! string, varchar(n) and char(n): the length is not enforced
	STRING,
	BINARY,
	DATE,
	TIME,
	TIMESTAMP,
	TIMESTAMP_TZ,
	UUID,
	VARIANT,
	ARRAY,
	MAP,
	STRUCT
};

//! A Hive column type string, parsed
struct HiveType {
	HiveTypeId id = HiveTypeId::STRING;
	//! DECIMAL's precision and scale
	uint8_t width = 0;
	uint8_t scale = 0;
	//! The element of an ARRAY, the key and value of a MAP, the fields of a STRUCT
	vector<HiveType> children;
	//! The field names of a STRUCT
	vector<string> field_names;

public:
	//! Parse a Hive column type string, e.g. 'int', 'decimal(10,2)', 'array<string>', 'struct<a:int,b:string>'
	static HiveType Parse(const string &hive_type);
	//! Whether two Hive column types read as the same DuckDB type, so 'int' and 'integer' agree; types that do not
	//! parse are compared as Hive compares them, ignoring case and whitespace
	static bool SameColumnType(const string &a, const string &b);
	//! The same type: struct field names are compared ignoring case, as DuckDB compares them
	bool operator==(const HiveType &other) const;
	bool operator!=(const HiveType &other) const;
};

} // namespace HIVE_NAMESPACE
