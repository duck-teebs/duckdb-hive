//===----------------------------------------------------------------------===//
//                         DuckDB
//
// hive/util/hive_string.hpp
//
//===----------------------------------------------------------------------===//

#pragma once

#include "hive/util/hive_common.hpp"

#ifndef HIVE_STANDALONE

#include "duckdb/common/string_util.hpp"

#else

#include <string_view>
#include <type_traits>

namespace duckdb_hive {

//! The argument of StringUtil::Format, as DuckDB's ExceptionFormatValue
struct HiveFormatValue {
	enum class Kind : uint8_t { SIGNED, UNSIGNED, DOUBLE, STRING };

	template <class T,
	          typename std::enable_if<std::is_same<T, float>::value || std::is_same<T, double>::value, int>::type = 0>
	HiveFormatValue(T value) : kind(Kind::DOUBLE), double_value(value) { // NOLINT: implicit by design
	}
	template <class T, typename std::enable_if<std::is_same<T, idx_t>::value, int>::type = 0>
	HiveFormatValue(T value) : kind(Kind::UNSIGNED), unsigned_value(value) { // NOLINT: implicit by design
	}
	//! As DuckDB's CreateFormatValue, any other number or enum is formatted as an int64_t
	template <class T, typename std::enable_if<(std::is_arithmetic<T>::value || std::is_enum<T>::value) &&
	                                               !std::is_same<T, float>::value && !std::is_same<T, double>::value &&
	                                               !std::is_same<T, idx_t>::value,
	                                           int>::type = 0>
	HiveFormatValue(T value) // NOLINT: implicit by design
	    : kind(Kind::SIGNED), signed_value(static_cast<int64_t>(value)) {
	}
	HiveFormatValue(const string &value) : kind(Kind::STRING), string_value(value) { // NOLINT: implicit by design
	}
	HiveFormatValue(const char *value) : kind(Kind::STRING), string_value(value) { // NOLINT: implicit by design
	}

	Kind kind;
	int64_t signed_value = 0;
	uint64_t unsigned_value = 0;
	double double_value = 0;
	string string_value;
};

class StringUtil {
public:
	template <typename... ARGS>
	static string Format(const string &fmt_str, const ARGS &...params) {
		if (sizeof...(ARGS) == 0) {
			return fmt_str;
		}
		vector<HiveFormatValue> values {HiveFormatValue(params)...};
		return FormatValues(fmt_str, values);
	}
	static string FormatValues(const string &fmt_str, const vector<HiveFormatValue> &values);

	static bool CharacterIsSpace(char c) {
		return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
	}
	static bool CharacterIsNewline(char c) {
		return c == '\n' || c == '\r';
	}
	static bool CharacterIsDigit(char c) {
		return c >= '0' && c <= '9';
	}
	static bool CharacterIsAlpha(char c) {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
	}
	static bool CharacterIsAlphaNumeric(char c) {
		return CharacterIsAlpha(c) || CharacterIsDigit(c);
	}
	static char CharacterToLower(char c) {
		return HiveCharacterToLower(c);
	}
	static char CharacterToUpper(char c) {
		if (c >= 'a' && c <= 'z') {
			return static_cast<char>(c - ('a' - 'A'));
		}
		return c;
	}

	static bool Contains(std::string_view haystack, std::string_view needle);
	static bool Contains(std::string_view haystack, const char &needle_char);
	static bool StartsWith(std::string_view str, std::string_view prefix);
	static bool EndsWith(std::string_view str, std::string_view suffix);
	static bool CIEquals(std::string_view l1, std::string_view l2);
	static bool CIEquals(const char *l1, idx_t l1_size, const char *l2, idx_t l2_size);
	static uint64_t CIHash(std::string_view str);
	static uint64_t CIHash(const char *str, idx_t size);
	static bool CILessThan(std::string_view l1, std::string_view l2);
	static bool CIStartsWith(std::string_view str, std::string_view prefix);
	static bool CIEndsWith(std::string_view str, std::string_view suffix);
	static string Lower(const string &str);
	static string Upper(const string &str);
	static void LTrim(string &str);
	static void RTrim(string &str);
	static void RTrim(string &str, const string &chars_to_trim);
	static void Trim(string &str);
	static string Replace(string source, const string &from, const string &to);
	static vector<string> Split(const string &str, char delimiter);
	static vector<string> Split(const string &input, const string &split);
	static string Join(const vector<string> &input, const string &separator);
	static string Join(const set<string> &input, const string &separator);
	template <class CONTAINER, class FUNC>
	static string Join(const CONTAINER &input, const string &separator, const FUNC &f) {
		string result;
		bool first = true;
		for (const auto &entry : input) {
			if (!first) {
				result += separator;
			}
			result += f(entry);
			first = false;
		}
		return result;
	}
	static unordered_map<string, string> ParseJSONMap(const string &json, bool ignore_errors = false);
	static string ToJSONMap(const unordered_map<string, string> &map);
	static string ToString(double value);
};

//! A JSON object of string values in the given order, as DuckDB writes exceptions
string HiveWriteJSONObject(const vector<pair<string, string>> &entries);

} // namespace duckdb_hive

#endif
