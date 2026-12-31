#include "hive/core/hive_types_duckdb.hpp"

#include "hive/catalog/hive_schema_entry.hpp"
#include "hive/core/hive_info.hpp"

#include "duckdb/common/hive_partitioning.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"
#include "duckdb/function/cast/cast_function_set.hpp"

namespace duckdb {

bool HiveTypes::PartitionValueIsNull(const string &str_value, const LogicalType &type) {
	if (str_value == HivePartitioning::DEFAULT_PARTITION_NAME) {
		return true;
	}
	// for a non-string column these are the spellings a NULL arrives as
	return type.id() != LogicalTypeId::VARCHAR && (StringUtil::CIEquals(str_value, "NULL") || str_value.empty());
}

Value HiveTypes::PartitionValue(ClientContext &context, const string &key, const string &str_value,
                                const LogicalType &type) {
	if (PartitionValueIsNull(str_value, type)) {
		return Value(type);
	}
	if (type.id() == LogicalTypeId::VARCHAR) {
		// verbatim: what the metastore holds IS the value
		return Value(str_value);
	}
	Value value(str_value);
	auto cast = value.TryCastAs(context, type);
	if (!cast) {
		throw PartitionValueError(key, str_value, type);
	}
	return std::move(*cast);
}

InvalidInputException HiveTypes::PartitionValueError(const string &key, const string &str_value,
                                                     const LogicalType &type) {
	return InvalidInputException("Unable to cast '%s' (from Hive partition column '%s') to: '%s'", str_value,
	                             StringUtil::Upper(key), type.ToString());
}

void HiveTypes::PartitionValues(ClientContext &context, const vector<HivePartitionInfo> &partitions, idx_t key_index,
                                Vector &result, vector<bool> &failed) {
	auto &type = result.GetType();
	failed.assign(partitions.size(), false);
	for (idx_t offset = 0; offset < partitions.size(); offset += STANDARD_VECTOR_SIZE) {
		auto count = MinValue<idx_t>(STANDARD_VECTOR_SIZE, partitions.size() - offset);
		Vector strings(LogicalType::VARCHAR, count);
		{
			auto writer = FlatVector::Writer<string_t>(strings, count);
			for (idx_t i = offset; i < offset + count; i++) {
				auto &values = partitions[i].values;
				if (key_index >= values.size()) {
					failed[i] = true;
					writer.WriteNull();
				} else if (PartitionValueIsNull(values[key_index], type)) {
					writer.WriteNull();
				} else {
					writer.WriteStringRef(string_t(values[key_index]));
				}
			}
		}
		if (type.id() == LogicalTypeId::VARCHAR) {
			VectorOperations::Copy(strings, result, count, 0, offset);
			continue;
		}
		Vector cast(type, count);
		string error;
		auto all_cast = VectorOperations::TryCast(context, strings, cast, count, &error);
		VectorOperations::Copy(cast, result, count, 0, offset);
		if (all_cast) {
			continue;
		}
		auto &string_validity = FlatVector::Validity(strings);
		auto &cast_validity = FlatVector::Validity(cast);
		for (idx_t i = 0; i < count; i++) {
			if (string_validity.RowIsValid(i) && !cast_validity.RowIsValid(i)) {
				failed[offset + i] = true;
			}
		}
	}
	FlatVector::SetSize(result, partitions.size());
}

bool HiveTypes::CanReadPartitionTypeAs(ClientContext &context, const LogicalType &from, const LogicalType &to) {
	if (from.IsNested() || to.IsNested() || HiveSchemaEntry::IsAllowedHiveTypeChange(from, to)) {
		return true;
	}
	if (from.id() == LogicalTypeId::DECIMAL && to.id() == LogicalTypeId::DECIMAL) {
		return true;
	}
	return CastFunctionSet::ImplicitCastCost(context, from, to) >= 0;
}

} // namespace duckdb
