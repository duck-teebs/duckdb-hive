#include "hive/core/hive_types_duckdb.hpp"

#include "duckdb/common/string_util.hpp"

namespace duckdb {

//! Hive type strings don't quote field names, and Spark reads a name starting with a digit as a number
static bool IsPlainHiveFieldName(const string &name) {
	if (name.empty() || StringUtil::CharacterIsDigit(name[0])) {
		return false;
	}
	for (auto c : name) {
		if (!StringUtil::CharacterIsAlphaNumeric(c) && c != '_') {
			return false;
		}
	}
	return true;
}

LogicalType HiveTypes::ToLogicalType(const string &hive_type) {
	return ToLogicalType(HiveType::Parse(hive_type));
}

LogicalType HiveTypes::ToLogicalType(const HiveType &type) {
	switch (type.id) {
	case HiveTypeId::BOOLEAN:
		return LogicalType::BOOLEAN;
	case HiveTypeId::TINYINT:
		return LogicalType::TINYINT;
	case HiveTypeId::SMALLINT:
		return LogicalType::SMALLINT;
	case HiveTypeId::INTEGER:
		return LogicalType::INTEGER;
	case HiveTypeId::BIGINT:
		return LogicalType::BIGINT;
	case HiveTypeId::FLOAT:
		return LogicalType::FLOAT;
	case HiveTypeId::DOUBLE:
		return LogicalType::DOUBLE;
	case HiveTypeId::DECIMAL:
		return LogicalType::DECIMAL(type.width, type.scale);
	case HiveTypeId::STRING:
		return LogicalType::VARCHAR;
	case HiveTypeId::BINARY:
		return LogicalType::BLOB;
	case HiveTypeId::DATE:
		return LogicalType::DATE;
	case HiveTypeId::TIME:
		return LogicalType::TIME;
	case HiveTypeId::TIMESTAMP:
		return LogicalType::TIMESTAMP;
	case HiveTypeId::TIMESTAMP_TZ:
		return LogicalType::TIMESTAMP_TZ;
	case HiveTypeId::UUID:
		return LogicalType::UUID;
	case HiveTypeId::VARIANT:
		return LogicalType::VARIANT();
	case HiveTypeId::ARRAY:
		return LogicalType::LIST(ToLogicalType(type.children[0]));
	case HiveTypeId::MAP:
		return LogicalType::MAP(ToLogicalType(type.children[0]), ToLogicalType(type.children[1]));
	case HiveTypeId::STRUCT: {
		child_list_t<LogicalType> children;
		for (idx_t i = 0; i < type.children.size(); i++) {
			children.emplace_back(type.field_names[i], ToLogicalType(type.children[i]));
		}
		return LogicalType::STRUCT(std::move(children));
	}
	}
	throw InternalException("Unknown HiveTypeId");
}

string HiveTypes::FromLogicalType(const LogicalType &type) {
	switch (type.id()) {
	case LogicalTypeId::BOOLEAN:
		return "boolean";
	case LogicalTypeId::TINYINT:
		return "tinyint";
	case LogicalTypeId::SMALLINT:
		return "smallint";
	case LogicalTypeId::INTEGER:
		return "int";
	case LogicalTypeId::BIGINT:
		return "bigint";
	case LogicalTypeId::UTINYINT:
		return "smallint";
	case LogicalTypeId::USMALLINT:
		return "int";
	case LogicalTypeId::UINTEGER:
		return "bigint";
	case LogicalTypeId::HUGEINT:
		return "decimal(38,0)";
	case LogicalTypeId::FLOAT:
		return "float";
	case LogicalTypeId::DOUBLE:
		return "double";
	case LogicalTypeId::DECIMAL: {
		uint32_t width;
		uint32_t scale;
		type.GetDecimalProperties(width, scale);
		return StringUtil::Format("decimal(%d,%d)", width, scale);
	}
	case LogicalTypeId::VARCHAR:
		return "string";
	case LogicalTypeId::BLOB:
		return "binary";
	case LogicalTypeId::DATE:
		return "date";
	case LogicalTypeId::TIME:
		return "time";
	case LogicalTypeId::TIMESTAMP:
		return "timestamp";
	case LogicalTypeId::TIMESTAMP_TZ:
		return "timestamptz";
	case LogicalTypeId::UUID:
		return "uuid";
	case LogicalTypeId::VARIANT:
		return "variant";
	case LogicalTypeId::LIST:
		return "array<" + FromLogicalType(ListType::GetChildType(type)) + ">";
	case LogicalTypeId::MAP:
		return "map<" + FromLogicalType(MapType::KeyType(type)) + "," + FromLogicalType(MapType::ValueType(type)) + ">";
	case LogicalTypeId::STRUCT: {
		vector<string> fields;
		auto &children = StructType::GetChildTypes(type);
		if (children.empty()) {
			throw NotImplementedException("DuckDB type '%s' can not be converted to a Hive type", type.ToString());
		}
		for (auto &child : children) {
			auto &name = child.first.GetIdentifierName();
			// Hive type strings do not quote field names, so these would change the type's structure
			if (name.empty() || name.find_first_of(":,<>`") != string::npos ||
			    StringUtil::CharacterIsSpace(name.front()) || StringUtil::CharacterIsSpace(name.back())) {
				throw NotImplementedException("Struct field name '%s' can not be stored in a Hive type", name);
			}
			fields.push_back(name + ":" + FromLogicalType(child.second));
		}
		return "struct<" + StringUtil::Join(fields, ",") + ">";
	}
	default:
		throw NotImplementedException("DuckDB type '%s' can not be converted to a Hive type", type.ToString());
	}
}

string HiveTypes::FromLogicalTypeForView(const LogicalType &type) {
	switch (type.id()) {
	case LogicalTypeId::BOOLEAN:
	case LogicalTypeId::TINYINT:
	case LogicalTypeId::SMALLINT:
	case LogicalTypeId::INTEGER:
	case LogicalTypeId::BIGINT:
	case LogicalTypeId::UTINYINT:
	case LogicalTypeId::USMALLINT:
	case LogicalTypeId::UINTEGER:
	case LogicalTypeId::FLOAT:
	case LogicalTypeId::DOUBLE:
	case LogicalTypeId::DECIMAL:
	case LogicalTypeId::VARCHAR:
	case LogicalTypeId::BLOB:
	case LogicalTypeId::DATE:
	case LogicalTypeId::TIMESTAMP:
		return FromLogicalType(type);
	case LogicalTypeId::UBIGINT:
		return "decimal(20,0)";
	case LogicalTypeId::HUGEINT:
	case LogicalTypeId::UHUGEINT:
		return "decimal(38,0)";
	case LogicalTypeId::TIMESTAMP_SEC:
	case LogicalTypeId::TIMESTAMP_MS:
	case LogicalTypeId::TIMESTAMP_NS:
	case LogicalTypeId::TIMESTAMP_TZ:
	case LogicalTypeId::TIMESTAMP_TZ_NS:
		return "timestamp";
	case LogicalTypeId::LIST:
		return "array<" + FromLogicalTypeForView(ListType::GetChildType(type)) + ">";
	case LogicalTypeId::ARRAY:
		return "array<" + FromLogicalTypeForView(ArrayType::GetChildType(type)) + ">";
	case LogicalTypeId::MAP:
		// Hive map keys are primitive
		if (MapType::KeyType(type).IsNested()) {
			return "string";
		}
		return "map<" + FromLogicalTypeForView(MapType::KeyType(type)) + "," +
		       FromLogicalTypeForView(MapType::ValueType(type)) + ">";
	case LogicalTypeId::STRUCT: {
		auto &children = StructType::GetChildTypes(type);
		if (children.empty()) {
			return "string";
		}
		vector<string> fields;
		for (auto &child : children) {
			auto &name = child.first.GetIdentifierName();
			if (!IsPlainHiveFieldName(name)) {
				return "string";
			}
			fields.push_back(name + ":" + FromLogicalTypeForView(child.second));
		}
		return "struct<" + StringUtil::Join(fields, ",") + ">";
	}
	default:
		return "string";
	}
}

} // namespace duckdb
