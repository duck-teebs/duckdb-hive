#include "hive/core/hive_types.hpp"

#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

#include <algorithm>

namespace HIVE_NAMESPACE {

//! DuckDB's widest decimal
static constexpr int64_t MAX_DECIMAL_WIDTH = 38;

struct HivePrimitiveType {
	const char *name;
	HiveTypeId id;
};

static const HivePrimitiveType PRIMITIVE_TYPES[] = {{"boolean", HiveTypeId::BOOLEAN},
                                                    {"bool", HiveTypeId::BOOLEAN},
                                                    {"tinyint", HiveTypeId::TINYINT},
                                                    {"smallint", HiveTypeId::SMALLINT},
                                                    {"int", HiveTypeId::INTEGER},
                                                    {"integer", HiveTypeId::INTEGER},
                                                    {"bigint", HiveTypeId::BIGINT},
                                                    {"long", HiveTypeId::BIGINT},
                                                    {"float", HiveTypeId::FLOAT},
                                                    {"real", HiveTypeId::FLOAT},
                                                    {"double", HiveTypeId::DOUBLE},
                                                    {"string", HiveTypeId::STRING},
                                                    {"binary", HiveTypeId::BINARY},
                                                    {"date", HiveTypeId::DATE},
                                                    {"time", HiveTypeId::TIME},
                                                    {"timestamp", HiveTypeId::TIMESTAMP},
                                                    {"timestamptz", HiveTypeId::TIMESTAMP_TZ},
                                                    {"timestamp with time zone", HiveTypeId::TIMESTAMP_TZ},
                                                    {"timestamp_with_local_time_zone", HiveTypeId::TIMESTAMP_TZ},
                                                    {"uuid", HiveTypeId::UUID},
                                                    {"variant", HiveTypeId::VARIANT}};

namespace {

//! Recursive descent parser for Hive style type strings
class HiveTypeParser {
public:
	explicit HiveTypeParser(const string &input) : input(input), pos(0) {
	}

	HiveType Parse() {
		auto result = ParseType();
		SkipWhitespace();
		if (pos != input.size()) {
			throw InvalidInputException("Unexpected trailing characters in Hive type '%s' at position %d", input, pos);
		}
		return result;
	}

private:
	void SkipWhitespace() {
		while (pos < input.size() && StringUtil::CharacterIsSpace(input[pos])) {
			pos++;
		}
	}

	bool Peek(char c) {
		SkipWhitespace();
		return pos < input.size() && input[pos] == c;
	}

	void Expect(char c) {
		if (!Peek(c)) {
			throw InvalidInputException("Expected '%c' in Hive type '%s' at position %d", c, input, pos);
		}
		pos++;
	}

	//! Read a type name
	string ReadIdentifier() {
		SkipWhitespace();
		auto start = pos;
		while (pos < input.size() && input[pos] != '<' && input[pos] != '>' && input[pos] != ',' && input[pos] != ':' &&
		       input[pos] != '(' && input[pos] != ')' && !StringUtil::CharacterIsSpace(input[pos])) {
			pos++;
		}
		if (start == pos) {
			throw InvalidInputException("Expected a type name in Hive type '%s' at position %d", input, pos);
		}
		return input.substr(start, pos - start);
	}

	//! Read a struct field name: everything up to its ':', as Hive allows spaces in field names, or quoted with
	//! backticks
	string ReadFieldName() {
		SkipWhitespace();
		if (pos < input.size() && input[pos] == '`') {
			pos++;
			auto start = pos;
			while (pos < input.size() && input[pos] != '`') {
				pos++;
			}
			if (pos >= input.size()) {
				throw InvalidInputException("Unterminated quoted identifier in Hive type '%s'", input);
			}
			auto result = input.substr(start, pos - start);
			pos++;
			return result;
		}
		auto start = pos;
		while (pos < input.size() && input[pos] != ':' && input[pos] != '<' && input[pos] != '>' && input[pos] != ',') {
			pos++;
		}
		auto result = input.substr(start, pos - start);
		StringUtil::RTrim(result);
		if (result.empty()) {
			throw InvalidInputException("Expected a field name in Hive type '%s' at position %d", input, pos);
		}
		return result;
	}

	int64_t ReadInteger() {
		SkipWhitespace();
		auto start = pos;
		while (pos < input.size() && StringUtil::CharacterIsDigit(input[pos])) {
			pos++;
		}
		if (start == pos) {
			throw InvalidInputException("Expected a number in Hive type '%s' at position %d", input, pos);
		}
		return std::stoll(input.substr(start, pos - start));
	}

	HiveType ParseType() {
		auto name = StringUtil::Lower(ReadIdentifier());
		HiveType result;
		if (name == "array") {
			Expect('<');
			result.id = HiveTypeId::ARRAY;
			result.children.push_back(ParseType());
			Expect('>');
			return result;
		}
		if (name == "map") {
			Expect('<');
			result.id = HiveTypeId::MAP;
			result.children.push_back(ParseType());
			Expect(',');
			result.children.push_back(ParseType());
			Expect('>');
			return result;
		}
		if (name == "struct") {
			Expect('<');
			result.id = HiveTypeId::STRUCT;
			while (true) {
				result.field_names.push_back(ReadFieldName());
				Expect(':');
				result.children.push_back(ParseType());
				if (Peek(',')) {
					pos++;
					continue;
				}
				break;
			}
			Expect('>');
			return result;
		}
		if (name == "decimal" || name == "numeric") {
			// decimal(precision, scale), defaults to decimal(10,0) like Hive
			int64_t width = 10;
			int64_t scale = 0;
			if (Peek('(')) {
				pos++;
				width = ReadInteger();
				if (Peek(',')) {
					pos++;
					scale = ReadInteger();
				}
				Expect(')');
			}
			if (width < 1 || width > MAX_DECIMAL_WIDTH || scale < 0 || scale > width) {
				throw InvalidInputException("Unsupported decimal type '%s' in Hive type", input);
			}
			result.id = HiveTypeId::DECIMAL;
			result.width = static_cast<uint8_t>(width);
			result.scale = static_cast<uint8_t>(scale);
			return result;
		}
		if (name == "varchar" || name == "char") {
			if (Peek('(')) {
				pos++;
				ReadInteger();
				Expect(')');
			}
			result.id = HiveTypeId::STRING;
			return result;
		}
		for (auto &primitive : PRIMITIVE_TYPES) {
			if (name == primitive.name) {
				result.id = primitive.id;
				return result;
			}
		}
		throw NotImplementedException("Hive type '%s' (in '%s') is not supported", name, input);
	}

private:
	const string &input;
	idx_t pos;
};

} // namespace

HiveType HiveType::Parse(const string &hive_type) {
	HiveTypeParser parser(hive_type);
	return parser.Parse();
}

bool HiveType::operator==(const HiveType &other) const {
	if (id != other.id || width != other.width || scale != other.scale || children != other.children ||
	    field_names.size() != other.field_names.size()) {
		return false;
	}
	for (idx_t i = 0; i < field_names.size(); i++) {
		if (!StringUtil::CIEquals(field_names[i], other.field_names[i])) {
			return false;
		}
	}
	return true;
}

bool HiveType::operator!=(const HiveType &other) const {
	return !(*this == other);
}

static string NormalizedHiveType(const string &type) {
	auto result = StringUtil::Lower(type);
	result.erase(std::remove_if(result.begin(), result.end(), StringUtil::CharacterIsSpace), result.end());
	return result;
}

bool HiveType::SameColumnType(const string &a, const string &b) {
	try {
		return Parse(a) == Parse(b);
	} catch (std::exception &) {
		// a type the parser can not read is compared as text
		return NormalizedHiveType(a) == NormalizedHiveType(b);
	}
}

} // namespace HIVE_NAMESPACE
