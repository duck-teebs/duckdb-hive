#pragma once

#include "hive/util/hive_common.hpp"

namespace HIVE_NAMESPACE {

//! An integer from 'min' to 'max' as DuckDB casts VARCHAR to BIGINT; throws for invalid UTF-8
bool TryParseInteger(const string &value, int64_t min, int64_t max, int64_t &result);
//! The first character of a string, false when it is empty or not valid UTF-8
bool TryFirstCharacter(const string &value, string &result);
//! Whether 'value' is valid UTF-8; else 'message' is DuckDB's error for it in 'context'
bool CheckUTF8(const string &value, const string &context, string &message);

} // namespace HIVE_NAMESPACE
