#include "hive/core/hive_location.hpp"

#include "hive/core/helpers.hpp"
#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

namespace HIVE_NAMESPACE {

static constexpr const char *HEX_DIGITS = "0123456789ABCDEF";

static void AppendPercentEncoded(string &result, char c) {
	auto byte = static_cast<uint8_t>(c);
	result += '%';
	result += HEX_DIGITS[byte >> 4];
	result += HEX_DIGITS[byte & 15];
}

static bool IsHexDigit(char c) {
	return StringUtil::CharacterIsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static uint8_t HexDigitValue(char c) {
	if (StringUtil::CharacterIsDigit(c)) {
		return static_cast<uint8_t>(c - '0');
	}
	return static_cast<uint8_t>(StringUtil::CharacterToLower(c) - 'a' + 10);
}

string ComparableLocation(const string &location) {
	auto result = location;
	StringUtil::RTrim(result, "/");
	auto scheme = StringUtil::Lower(result.substr(0, 6));
	if (scheme == "s3a://" || scheme == "s3n://") {
		result = "s3://" + result.substr(6);
	} else if (StringUtil::Lower(result.substr(0, 5)) == "s3://") {
		result = "s3://" + result.substr(5);
	}
	return result;
}

bool LocationsOverlap(const string &a, const string &b) {
	return a == b || StringUtil::StartsWith(a, b + "/") || StringUtil::StartsWith(b, a + "/");
}

string HivePartitionEscape(const string &input) {
	string result;
	for (auto c : input) {
		if (StringUtil::CharacterIsAlphaNumeric(c) || c == '_' || c == '-' || c == '~' || c == '.') {
			result += c;
		} else {
			AppendPercentEncoded(result, c);
		}
	}
	return result;
}

string HivePartitionEscapeValue(const string &input) {
	auto result = HivePartitionEscape(input);
	// on a case-insensitive file system a value that differs only in case would land in the NULL directory
	if (!StringUtil::CIEquals(result, HIVE_DEFAULT_PARTITION_NAME)) {
		return result;
	}
	string escaped;
	AppendPercentEncoded(escaped, result[0]);
	return escaped + result.substr(1);
}

string HivePartitionUnescape(const string &input) {
	string result;
	for (idx_t i = 0; i < input.size(); i++) {
		if (input[i] == '%' && i + 2 < input.size() && IsHexDigit(input[i + 1]) && IsHexDigit(input[i + 2])) {
			result += static_cast<char>((HexDigitValue(input[i + 1]) << 4) + HexDigitValue(input[i + 2]));
			i += 2;
		} else {
			result += input[i];
		}
	}
	string message;
	if (!CheckUTF8(result, "URL decoding", message)) {
		throw InvalidInputException("Failed to decode string \"%s\" using URL decoding - decoded value is invalid UTF8",
		                            input);
	}
	return result;
}

string HivePartitionComponent(const string &key, const string &value) {
	auto escaped_value = value == HIVE_DEFAULT_PARTITION_NAME ? value : HivePartitionEscapeValue(value);
	return HivePartitionEscape(key) + "=" + escaped_value;
}

bool ParseHivePartitionComponent(const string &component, string &key, string &value) {
	auto equals = component.find('=');
	if (equals == string::npos) {
		return false;
	}
	key = HivePartitionUnescape(component.substr(0, equals));
	value = HivePartitionUnescape(component.substr(equals + 1));
	return true;
}

bool IsDataFilePath(const string &path, const string &prefix) {
	auto comparable_path = ComparableLocation(path);
	auto base = ComparableLocation(prefix) + "/";
	if (!StringUtil::StartsWith(comparable_path, base)) {
		return false;
	}
	auto components = StringUtil::Split(comparable_path.substr(base.size()), '/');
	for (auto &component : components) {
		if (component.empty() || component[0] == '_' || component[0] == '.') {
			return false;
		}
	}
	return !components.empty() && !StringUtil::EndsWith(components.back(), "_$folder$");
}

} // namespace HIVE_NAMESPACE
