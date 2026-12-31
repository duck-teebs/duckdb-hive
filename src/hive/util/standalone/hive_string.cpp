#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

#include <algorithm>
#include <cfenv>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace duckdb_hive {

namespace {

[[noreturn]] void ThrowFormatError(const string &fmt_str) {
	throw InternalException(string("Primary exception: ") + fmt_str +
	                        "\nSecondary exception in ExceptionFormatValue: invalid format string");
}

[[noreturn]] void ThrowUnsupportedFormat(const string &fmt_str) {
	throw InternalException(string("Primary exception: ") + fmt_str +
	                        "\nSecondary exception in ExceptionFormatValue: format specifier not supported by the "
	                        "standalone build");
}

//! snprintf and strtod follow the host's rounding mode; DuckDB's number conversions always round to nearest
class RoundToNearest {
public:
	RoundToNearest() : mode(std::fegetround()) {
		if (mode != FE_TONEAREST) {
			std::fesetround(FE_TONEAREST);
		}
	}
	~RoundToNearest() {
		if (mode != FE_TONEAREST) {
			std::fesetround(mode);
		}
	}

private:
	int mode;
};

//! printf output in the "C" locale, whatever LC_NUMERIC the host set
string PrintDouble(const char *format, int precision, double value) {
	RoundToNearest round_to_nearest;
	auto size = snprintf(nullptr, 0, format, precision, value);
	string result(static_cast<size_t>(size) + 1, '\0');
	snprintf(&result[0], result.size(), format, precision, value);
	result.resize(static_cast<size_t>(size));
	string point = localeconv()->decimal_point;
	if (point != ".") {
		auto dot = result.find(point);
		if (dot != string::npos) {
			result.replace(dot, point.size(), ".");
		}
	}
	return result;
}

//! strtod in the "C" locale; false unless all of 'text' is read
bool ParseDouble(string text, double &result) {
	RoundToNearest round_to_nearest;
	string point = localeconv()->decimal_point;
	if (point != ".") {
		auto dot = text.find('.');
		if (dot != string::npos) {
			text.replace(dot, 1, point);
		}
	}
	char *end = nullptr;
	result = strtod(text.c_str(), &end);
	return end == text.c_str() + text.size();
}

//! A 128-bit two's complement integer: DuckDB formats every integer as a hugeint
struct Int128 {
	uint64_t high = 0;
	uint64_t low = 0;

	bool IsNegative() const {
		return (high >> 63) != 0;
	}
	bool IsZero() const {
		return high == 0 && low == 0;
	}
	Int128 Negate() const {
		Int128 result;
		result.low = ~low + 1;
		result.high = ~high + (result.low == 0 ? 1 : 0);
		return result;
	}
	static Int128 SignExtend(uint64_t value, idx_t bytes) {
		Int128 result;
		if (bytes < 8) {
			auto bits = bytes * 8;
			value &= (uint64_t(1) << bits) - 1;
			if ((value >> (bits - 1)) != 0) {
				value |= ~uint64_t(0) << bits;
			}
		}
		result.low = value;
		result.high = static_cast<int64_t>(value) < 0 ? ~uint64_t(0) : 0;
		return result;
	}
	static Int128 ZeroExtend(uint64_t value, idx_t bytes) {
		Int128 result;
		result.low = bytes < 8 ? value & ((uint64_t(1) << (bytes * 8)) - 1) : value;
		return result;
	}
	string Digits(uint32_t base, bool upper) const {
		const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
		uint64_t parts[4] = {high >> 32, high & 0xFFFFFFFF, low >> 32, low & 0xFFFFFFFF};
		string result;
		do {
			uint64_t remainder = 0;
			for (auto &part : parts) {
				auto current = (remainder << 32) | part;
				part = current / base;
				remainder = current % base;
			}
			result += digits[remainder];
		} while (parts[0] != 0 || parts[1] != 0 || parts[2] != 0 || parts[3] != 0);
		return string(result.rbegin(), result.rend());
	}
};

Int128 ToInt128(const HiveFormatValue &value) {
	if (value.kind == HiveFormatValue::Kind::SIGNED) {
		return Int128::SignExtend(static_cast<uint64_t>(value.signed_value), 8);
	}
	return Int128::ZeroExtend(value.unsigned_value, 8);
}

enum class FormatAlign : uint8_t { RIGHT, LEFT, NUMERIC };

struct FormatSpec {
	FormatAlign align = FormatAlign::RIGHT;
	char fill = ' ';
	char sign = '\0';
	bool alternate = false;
	idx_t width = 0;
	optional_idx precision;
};

//! fmt's parse_nonnegative_int: a leading '0' is read on its own, values above INT_MAX are an error
bool ParseNonNegative(const string &fmt_str, idx_t &pos, idx_t &result) {
	if (fmt_str[pos] == '0') {
		pos++;
		result = 0;
		return true;
	}
	result = 0;
	while (pos < fmt_str.size() && StringUtil::CharacterIsDigit(fmt_str[pos])) {
		result = result * 10 + static_cast<idx_t>(fmt_str[pos] - '0');
		if (result > static_cast<idx_t>(NumericLimits<int32_t>::Maximum())) {
			return false;
		}
		pos++;
	}
	return true;
}

idx_t CodePointCount(const char *data, idx_t size) {
	idx_t count = 0;
	for (idx_t i = 0; i < size; i++) {
		count += (static_cast<uint8_t>(data[i]) & 0xC0) != 0x80;
	}
	return count;
}

//! Pads to the width in code points; a %c byte counts as one whatever its value
void WritePadded(const FormatSpec &spec, const string &value, string &result, bool single_char = false) {
	auto size = spec.width == 0 || single_char ? value.size() : CodePointCount(value.data(), value.size());
	if (spec.width <= size) {
		result += value;
		return;
	}
	auto padding = string(spec.width - size, spec.fill);
	if (spec.align == FormatAlign::RIGHT) {
		result += padding + value;
	} else {
		result += value + padding;
	}
}

void WriteInteger(const FormatSpec &spec, char type, Int128 value, bool is_signed, string &result) {
	string prefix;
	if (is_signed && value.IsNegative()) {
		prefix = "-";
		value = value.Negate();
	} else if (spec.sign != '\0') {
		prefix = string(1, spec.sign);
	}
	string digits;
	switch (type) {
	case 'd':
		digits = value.Digits(10, false);
		break;
	case 'x':
	case 'X':
		if (spec.alternate) {
			prefix += string("0") + type;
		}
		digits = value.Digits(16, type == 'X');
		break;
	case 'b':
	case 'B':
		if (spec.alternate) {
			prefix += string("0") + type;
		}
		digits = value.Digits(2, false);
		break;
	default:
		digits = value.Digits(8, false);
		if (spec.alternate && (!spec.precision.IsValid() || spec.precision.GetIndex() <= digits.size()) &&
		    !value.IsZero()) {
			prefix += "0";
		}
		break;
	}
	string number;
	if (spec.align == FormatAlign::NUMERIC) {
		auto size = prefix.size() + digits.size();
		number = prefix + string(spec.width > size ? spec.width - size : 0, '0') + digits;
	} else if (spec.precision.IsValid() && spec.precision.GetIndex() > digits.size()) {
		number = prefix + string(spec.precision.GetIndex() - digits.size(), '0') + digits;
	} else {
		number = prefix + digits;
	}
	WritePadded(spec, number, result);
}

void WriteDouble(const string &fmt_str, FormatSpec spec, char type, double value, string &result) {
	char sign = spec.sign;
	if (std::signbit(value)) {
		sign = '-';
		value = -value;
	}
	bool upper = type == 'F' || type == 'E';
	if (!std::isfinite(value)) {
		string text = sign == '\0' ? "" : string(1, sign);
		text += std::isinf(value) ? (upper ? "INF" : "inf") : (upper ? "NAN" : "nan");
		if (spec.align == FormatAlign::NUMERIC) {
			spec.align = FormatAlign::LEFT;
		}
		WritePadded(spec, text, result);
		return;
	}
	auto precision = spec.precision.IsValid() ? spec.precision.GetIndex() : 6;
	if (precision > 1000000) {
		ThrowFormatError(fmt_str);
	}
	auto text = PrintDouble(type == 'f' || type == 'F' ? "%.*f"
	                        : upper                    ? "%.*E"
	                                                   : "%.*e",
	                        static_cast<int>(precision), value);
	if (spec.align == FormatAlign::NUMERIC) {
		if (sign != '\0') {
			result += sign;
			sign = '\0';
			if (spec.width != 0) {
				spec.width--;
			}
		}
		spec.align = FormatAlign::RIGHT;
	}
	WritePadded(spec, sign == '\0' ? text : string(1, sign) + text, result);
}

//! The size of the integer type a printf length modifier converts to, 16 for none
idx_t LengthModifierSize(const string &modifier) {
	if (modifier == "hh") {
		return 1;
	}
	if (modifier == "h") {
		return sizeof(short);
	}
	if (modifier == "l") {
		return sizeof(long);
	}
	if (modifier == "ll") {
		return sizeof(long long);
	}
	if (modifier == "j") {
		return sizeof(intmax_t);
	}
	if (modifier == "z") {
		return sizeof(size_t);
	}
	if (modifier == "t") {
		return sizeof(ptrdiff_t);
	}
	return 16;
}

bool IsFloatType(char type) {
	return StringUtil::Contains("aAeEfFgG", type);
}

//! fmt's arg_converter: the integer a length modifier and conversion make of DuckDB's 128-bit argument
Int128 ConvertInteger(Int128 value, idx_t size, char type, bool &is_signed) {
	is_signed = type == 'd' || type == 'i' || IsFloatType(type);
	if (size <= 4) {
		return is_signed ? Int128::SignExtend(value.low, size) : Int128::ZeroExtend(value.low, size);
	}
	if (is_signed && size <= 8) {
		return Int128::SignExtend(value.low, 8);
	}
	return value;
}

} // namespace

//! fmt's printf as DuckDB's ExceptionFormatValue calls it, for integers, characters, strings and %f/%e doubles
string StringUtil::FormatValues(const string &fmt_str, const vector<HiveFormatValue> &values) {
	string result;
	idx_t value_index = 0;
	idx_t pos = 0;
	while (pos < fmt_str.size()) {
		auto c = fmt_str[pos++];
		if (c != '%') {
			result += c;
			continue;
		}
		if (pos < fmt_str.size() && fmt_str[pos] == '%') {
			result += '%';
			pos++;
			continue;
		}
		if (pos >= fmt_str.size()) {
			ThrowFormatError(fmt_str);
		}
		FormatSpec spec;
		bool zero = false;
		bool left = false;
		bool parse_flags = true;
		idx_t number;
		if (CharacterIsDigit(fmt_str[pos])) {
			auto first = fmt_str[pos];
			if (!ParseNonNegative(fmt_str, pos, number)) {
				ThrowFormatError(fmt_str);
			}
			if (pos < fmt_str.size() && fmt_str[pos] == '$') {
				ThrowUnsupportedFormat(fmt_str);
			}
			zero = first == '0';
			if (number != 0) {
				spec.width = number;
				parse_flags = false;
			}
		}
		if (parse_flags) {
			for (; pos < fmt_str.size() && Contains("-+0 #,'_", fmt_str[pos]); pos++) {
				switch (fmt_str[pos]) {
				case '-':
					left = true;
					break;
				case '+':
					spec.sign = '+';
					break;
				case '0':
					zero = true;
					break;
				case ' ':
					spec.sign = ' ';
					break;
				case '#':
					spec.alternate = true;
					break;
				default:
					ThrowUnsupportedFormat(fmt_str);
				}
			}
			if (pos < fmt_str.size() && fmt_str[pos] == '*') {
				ThrowUnsupportedFormat(fmt_str);
			}
			if (pos < fmt_str.size() && CharacterIsDigit(fmt_str[pos])) {
				if (!ParseNonNegative(fmt_str, pos, spec.width)) {
					ThrowFormatError(fmt_str);
				}
			}
		}
		bool empty_precision = false;
		if (pos < fmt_str.size() && fmt_str[pos] == '.') {
			pos++;
			if (pos < fmt_str.size() && CharacterIsDigit(fmt_str[pos])) {
				idx_t precision;
				if (!ParseNonNegative(fmt_str, pos, precision)) {
					ThrowFormatError(fmt_str);
				}
				spec.precision = precision;
			} else if (pos < fmt_str.size() && fmt_str[pos] == '*') {
				ThrowUnsupportedFormat(fmt_str);
			} else {
				spec.precision = 0;
				empty_precision = true;
			}
		}
		if (value_index >= values.size()) {
			ThrowFormatError(fmt_str);
		}
		auto &value = values[value_index++];
		bool is_integer = value.kind == HiveFormatValue::Kind::SIGNED || value.kind == HiveFormatValue::Kind::UNSIGNED;
		auto integer = is_integer ? ToInt128(value) : Int128();
		if (spec.alternate && is_integer && integer.IsZero()) {
			spec.alternate = false;
		}
		if (left) {
			spec.align = FormatAlign::LEFT;
		}
		if (zero) {
			if (is_integer || value.kind == HiveFormatValue::Kind::DOUBLE) {
				spec.align = FormatAlign::NUMERIC;
				spec.fill = '0';
			}
		}
		string modifier;
		if (pos < fmt_str.size() && Contains("hljztL", fmt_str[pos])) {
			modifier = fmt_str[pos++];
			if ((modifier == "h" || modifier == "l") && pos < fmt_str.size() && fmt_str[pos] == modifier[0]) {
				modifier += fmt_str[pos++];
			}
		}
		if (pos >= fmt_str.size()) {
			ThrowFormatError(fmt_str);
		}
		auto type = fmt_str[pos++];
		bool is_signed = true;
		if (is_integer && modifier != "L") {
			integer = ConvertInteger(integer, LengthModifierSize(modifier), type, is_signed);
		}
		if (is_integer) {
			if (type == 'i' || type == 'u') {
				type = 'd';
			}
			if (type == 'd' && empty_precision) {
				ThrowUnsupportedFormat(fmt_str);
			}
			if (type == 'c') {
				spec.sign = '\0';
				spec.alternate = false;
				spec.align = FormatAlign::RIGHT;
				WritePadded(spec, string(1, static_cast<char>(static_cast<uint32_t>(integer.low))), result, true);
			} else if (Contains("dxXbBo", type)) {
				WriteInteger(spec, type, integer, is_signed, result);
			} else if (Contains("nlL", type)) {
				ThrowUnsupportedFormat(fmt_str);
			} else {
				ThrowFormatError(fmt_str);
			}
		} else if (value.kind == HiveFormatValue::Kind::DOUBLE) {
			if (Contains("aAgG", type) || (IsFloatType(type) && spec.alternate)) {
				ThrowUnsupportedFormat(fmt_str);
			}
			if (!Contains("eEfF", type)) {
				ThrowFormatError(fmt_str);
			}
			WriteDouble(fmt_str, spec, type, value.double_value, result);
		} else {
			if (type != 's') {
				ThrowFormatError(fmt_str);
			}
			auto &str = value.string_value;
			auto size = str.size();
			if (spec.precision.IsValid()) {
				idx_t code_points = 0;
				for (idx_t i = 0; i < str.size(); i++) {
					if ((static_cast<uint8_t>(str[i]) & 0xC0) != 0x80) {
						if (code_points == spec.precision.GetIndex()) {
							size = i;
							break;
						}
						code_points++;
					}
				}
			}
			WritePadded(spec, str.substr(0, size), result);
		}
	}
	return result;
}

namespace {

struct JSONScalar {
	enum class Type : uint8_t { STRING, UNSIGNED, SIGNED, DOUBLE, BOOLEAN, JSON_NULL };

	Type type = Type::JSON_NULL;
	string str;
	uint64_t unsigned_value = 0;
	int64_t signed_value = 0;
	double double_value = 0;
	bool boolean = false;
};

//! The shortest digits that read back as 'value' (> 0), and the decimal exponent of the first digit
void ShortestDigits(double value, string &digits, int32_t &exponent) {
	string text;
	for (int precision = 1; precision <= 17; precision++) {
		text = PrintDouble("%.*e", precision - 1, value);
		double parsed;
		if (precision == 17 || (ParseDouble(text, parsed) && parsed == value)) {
			break;
		}
	}
	auto e = text.find('e');
	exponent = static_cast<int32_t>(strtol(text.c_str() + e + 1, nullptr, 10));
	digits.clear();
	for (idx_t i = 0; i < e; i++) {
		if (StringUtil::CharacterIsDigit(text[i])) {
			digits += text[i];
		}
	}
	while (digits.size() > 1 && digits.back() == '0') {
		digits.pop_back();
	}
}

//! A double as yyjson writes it: shortest round-trip digits, plain notation for decimal point positions in (-6, 21]
string WriteJSONDouble(double value) {
	string result = std::signbit(value) ? "-" : "";
	value = std::fabs(value);
	if (value == 0) {
		return result + "0.0";
	}
	string digits;
	int32_t exponent;
	ShortestDigits(value, digits, exponent);
	auto dot_pos = exponent + 1;
	bool subnormal = value < (std::numeric_limits<double>::min)();
	if (!subnormal && -6 < dot_pos && dot_pos <= 21) {
		if (dot_pos <= 0) {
			return result + "0." + string(static_cast<size_t>(-dot_pos), '0') + digits;
		}
		auto dot = static_cast<idx_t>(dot_pos);
		if (digits.size() <= dot) {
			return result + digits + string(dot - digits.size(), '0') + ".0";
		}
		return result + digits.substr(0, dot) + "." + digits.substr(dot);
	}
	result += digits.substr(0, 1);
	if (digits.size() > 1) {
		result += "." + digits.substr(1);
	}
	return result + "e" + std::to_string(exponent);
}

void WriteJSONString(const string &value, string &result) {
	result += '"';
	for (auto c : value) {
		switch (c) {
		case '"':
			result += "\\\"";
			break;
		case '\\':
			result += "\\\\";
			break;
		case '\b':
			result += "\\b";
			break;
		case '\f':
			result += "\\f";
			break;
		case '\n':
			result += "\\n";
			break;
		case '\r':
			result += "\\r";
			break;
		case '\t':
			result += "\\t";
			break;
		default:
			if (static_cast<uint8_t>(c) < 0x20) {
				const char *hex = "0123456789ABCDEF";
				result += "\\u00";
				result += hex[static_cast<uint8_t>(c) >> 4];
				result += hex[static_cast<uint8_t>(c) & 0xF];
			} else {
				result += c;
			}
		}
	}
	result += '"';
}

void WriteJSONScalar(const JSONScalar &value, string &result) {
	switch (value.type) {
	case JSONScalar::Type::STRING:
		WriteJSONString(value.str, result);
		break;
	case JSONScalar::Type::UNSIGNED:
		result += std::to_string(value.unsigned_value);
		break;
	case JSONScalar::Type::SIGNED:
		result += std::to_string(value.signed_value);
		break;
	case JSONScalar::Type::DOUBLE:
		result += WriteJSONDouble(value.double_value);
		break;
	case JSONScalar::Type::BOOLEAN:
		result += value.boolean ? "true" : "false";
		break;
	case JSONScalar::Type::JSON_NULL:
		result += "null";
		break;
	}
}

string ScalarToString(const JSONScalar &value) {
	switch (value.type) {
	case JSONScalar::Type::STRING:
		return value.str;
	case JSONScalar::Type::DOUBLE:
		return StringUtil::ToString(value.double_value);
	default: {
		string result;
		WriteJSONScalar(value, result);
		return result;
	}
	}
}

//! Reads JSON as DuckDB's JSON library (yyjson) does, without recursion: nesting depth is unlimited there too
class JSONReader {
public:
	explicit JSONReader(const string &json_p) : json(json_p) {
	}

	//! The members of a top-level object, with nested values as minified JSON
	bool ReadObjectMembers(vector<pair<string, string>> &members) {
		SkipSpace();
		if (!Consume('{')) {
			return false;
		}
		SkipSpace();
		if (!Consume('}')) {
			while (true) {
				SkipSpace();
				string key;
				if (!Peek('"') || !ReadString(key)) {
					return false;
				}
				SkipSpace();
				if (!Consume(':')) {
					return false;
				}
				SkipSpace();
				string value;
				if (Peek('{') || Peek('[')) {
					if (!ReadContainer(value)) {
						return false;
					}
				} else {
					JSONScalar scalar;
					if (!ReadScalar(scalar)) {
						return false;
					}
					value = ScalarToString(scalar);
				}
				members.emplace_back(std::move(key), std::move(value));
				SkipSpace();
				if (Consume(',')) {
					continue;
				}
				if (!Consume('}')) {
					return false;
				}
				break;
			}
		}
		SkipSpace();
		return pos == json.size();
	}

private:
	void SkipSpace() {
		while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r')) {
			pos++;
		}
	}
	bool Peek(char c) const {
		return pos < json.size() && json[pos] == c;
	}
	bool Consume(char c) {
		if (Peek(c)) {
			pos++;
			return true;
		}
		return false;
	}
	bool ConsumeLiteral(const char *literal) {
		auto length = strlen(literal);
		if (json.compare(pos, length, literal) != 0) {
			return false;
		}
		pos += length;
		return true;
	}
	//! An object or array as yyjson writes it back: minified, numbers and escapes normalized
	bool ReadContainer(string &result) {
		vector<char> open;
		bool first = true;
		open.push_back(json[pos]);
		result += json[pos++];
		while (!open.empty()) {
			SkipSpace();
			char close = open.back() == '{' ? '}' : ']';
			if (Consume(close)) {
				result += close;
				open.pop_back();
				first = false;
				continue;
			}
			if (!first) {
				if (!Consume(',')) {
					return false;
				}
				result += ',';
				SkipSpace();
			}
			first = false;
			if (open.back() == '{') {
				string key;
				if (!Peek('"') || !ReadString(key)) {
					return false;
				}
				WriteJSONString(key, result);
				SkipSpace();
				if (!Consume(':')) {
					return false;
				}
				result += ':';
				SkipSpace();
			}
			if (Peek('{') || Peek('[')) {
				open.push_back(json[pos]);
				result += json[pos++];
				first = true;
				continue;
			}
			JSONScalar scalar;
			if (!ReadScalar(scalar)) {
				return false;
			}
			WriteJSONScalar(scalar, result);
		}
		return true;
	}
	bool ReadScalar(JSONScalar &result) {
		if (pos >= json.size()) {
			return false;
		}
		switch (json[pos]) {
		case '"':
			result.type = JSONScalar::Type::STRING;
			return ReadString(result.str);
		case 't':
			result.type = JSONScalar::Type::BOOLEAN;
			result.boolean = true;
			return ConsumeLiteral("true");
		case 'f':
			result.type = JSONScalar::Type::BOOLEAN;
			return ConsumeLiteral("false");
		case 'n':
			result.type = JSONScalar::Type::JSON_NULL;
			return ConsumeLiteral("null");
		default:
			return ReadNumber(result);
		}
	}
	bool ReadHex(uint32_t &code) {
		if (pos + 4 > json.size()) {
			return false;
		}
		code = 0;
		for (idx_t i = 0; i < 4; i++) {
			auto c = json[pos++];
			code <<= 4;
			if (c >= '0' && c <= '9') {
				code |= static_cast<uint32_t>(c - '0');
			} else if (c >= 'a' && c <= 'f') {
				code |= static_cast<uint32_t>(c - 'a' + 10);
			} else if (c >= 'A' && c <= 'F') {
				code |= static_cast<uint32_t>(c - 'A' + 10);
			} else {
				return false;
			}
		}
		return true;
	}
	static void AppendUTF8(uint32_t code, string &result) {
		if (code < 0x80) {
			result += static_cast<char>(code);
		} else if (code < 0x800) {
			result += static_cast<char>(0xC0 | (code >> 6));
			result += static_cast<char>(0x80 | (code & 0x3F));
		} else if (code < 0x10000) {
			result += static_cast<char>(0xE0 | (code >> 12));
			result += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
			result += static_cast<char>(0x80 | (code & 0x3F));
		} else {
			result += static_cast<char>(0xF0 | (code >> 18));
			result += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
			result += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
			result += static_cast<char>(0x80 | (code & 0x3F));
		}
	}
	//! Raw control characters and invalid UTF-8 are kept, as DuckDB reads with ALLOW_INVALID_UNICODE
	bool ReadString(string &result) {
		pos++;
		while (pos < json.size()) {
			auto c = json[pos++];
			if (c == '"') {
				return true;
			}
			if (c != '\\') {
				result += c;
				continue;
			}
			if (pos >= json.size()) {
				return false;
			}
			auto escaped = json[pos++];
			switch (escaped) {
			case '"':
			case '\\':
			case '/':
				result += escaped;
				break;
			case 'b':
				result += '\b';
				break;
			case 'f':
				result += '\f';
				break;
			case 'n':
				result += '\n';
				break;
			case 'r':
				result += '\r';
				break;
			case 't':
				result += '\t';
				break;
			case 'u': {
				uint32_t code;
				if (!ReadHex(code)) {
					return false;
				}
				if (code >= 0xDC00 && code <= 0xDFFF) {
					return false;
				}
				if (code >= 0xD800 && code <= 0xDBFF) {
					uint32_t low;
					if (!Consume('\\') || !Consume('u') || !ReadHex(low) || low < 0xDC00 || low > 0xDFFF) {
						return false;
					}
					code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
				}
				AppendUTF8(code, result);
				break;
			}
			default:
				return false;
			}
		}
		return false;
	}
	bool ReadDigits() {
		if (pos >= json.size() || !StringUtil::CharacterIsDigit(json[pos])) {
			return false;
		}
		while (pos < json.size() && StringUtil::CharacterIsDigit(json[pos])) {
			pos++;
		}
		return true;
	}
	//! Integers that fit 64 bits stay integers, others (and fractions/exponents) are doubles; overflow is an error
	bool ReadNumber(JSONScalar &result) {
		auto start = pos;
		bool negative = Consume('-');
		if (Consume('0')) {
			if (pos < json.size() && StringUtil::CharacterIsDigit(json[pos])) {
				return false;
			}
		} else if (!ReadDigits()) {
			return false;
		}
		auto integer_end = pos;
		bool is_double = false;
		if (Consume('.')) {
			is_double = true;
			if (!ReadDigits()) {
				return false;
			}
		}
		if (Consume('e') || Consume('E')) {
			is_double = true;
			if (!Consume('+')) {
				Consume('-');
			}
			if (!ReadDigits()) {
				return false;
			}
		}
		if (!is_double) {
			uint64_t magnitude = 0;
			bool overflow = false;
			for (auto i = start + negative; i < integer_end; i++) {
				auto digit = static_cast<uint64_t>(json[i] - '0');
				if (magnitude > (NumericLimits<uint64_t>::Maximum() - digit) / 10) {
					overflow = true;
					break;
				}
				magnitude = magnitude * 10 + digit;
			}
			if (!overflow && !negative) {
				result.type = JSONScalar::Type::UNSIGNED;
				result.unsigned_value = magnitude;
				return true;
			}
			if (!overflow && magnitude <= (uint64_t(1) << 63)) {
				result.type = JSONScalar::Type::SIGNED;
				result.signed_value = magnitude == (uint64_t(1) << 63) ? NumericLimits<int64_t>::Minimum()
				                                                       : -static_cast<int64_t>(magnitude);
				return true;
			}
		}
		double value;
		if (!ParseDouble(json.substr(start, pos - start), value) || std::isinf(value)) {
			return false;
		}
		result.type = JSONScalar::Type::DOUBLE;
		result.double_value = value;
		return true;
	}

	const string &json;
	idx_t pos = 0;
};

} // namespace

string HiveWriteJSONObject(const vector<pair<string, string>> &entries) {
	string result = "{";
	for (idx_t i = 0; i < entries.size(); i++) {
		if (i > 0) {
			result += ',';
		}
		WriteJSONString(entries[i].first, result);
		result += ':';
		WriteJSONString(entries[i].second, result);
	}
	return result + "}";
}

bool StringUtil::Contains(std::string_view haystack, std::string_view needle) {
	return haystack.find(needle) != std::string_view::npos;
}

bool StringUtil::Contains(std::string_view haystack, const char &needle_char) {
	return haystack.find(needle_char) != std::string_view::npos;
}

bool StringUtil::StartsWith(std::string_view str, std::string_view prefix) {
	return prefix.size() <= str.size() && str.substr(0, prefix.size()) == prefix;
}

bool StringUtil::EndsWith(std::string_view str, std::string_view suffix) {
	return suffix.size() <= str.size() && str.substr(str.size() - suffix.size()) == suffix;
}

bool StringUtil::CIEquals(std::string_view l1, std::string_view l2) {
	return HiveCIEquals(l1.data(), l1.size(), l2.data(), l2.size());
}

bool StringUtil::CIStartsWith(std::string_view str, std::string_view prefix) {
	return prefix.size() <= str.size() && CIEquals(str.substr(0, prefix.size()), prefix);
}

bool StringUtil::CIEndsWith(std::string_view str, std::string_view suffix) {
	return suffix.size() <= str.size() && CIEquals(str.substr(str.size() - suffix.size()), suffix);
}

string StringUtil::Lower(const string &str) {
	string copy(str);
	std::transform(copy.begin(), copy.end(), copy.begin(), [](char c) { return CharacterToLower(c); });
	return copy;
}

string StringUtil::Upper(const string &str) {
	string copy(str);
	std::transform(copy.begin(), copy.end(), copy.begin(), [](char c) { return CharacterToUpper(c); });
	return copy;
}

void StringUtil::LTrim(string &str) {
	auto it = str.begin();
	while (it != str.end() && CharacterIsSpace(*it)) {
		it++;
	}
	str.erase(str.begin(), it);
}

void StringUtil::RTrim(string &str) {
	str.erase(std::find_if(str.rbegin(), str.rend(), [](char ch) { return !CharacterIsSpace(ch); }).base(), str.end());
}

void StringUtil::RTrim(string &str, const string &chars_to_trim) {
	str.erase(std::find_if(str.rbegin(), str.rend(),
	                       [&chars_to_trim](char ch) { return chars_to_trim.find(ch) == string::npos; })
	              .base(),
	          str.end());
}

void StringUtil::Trim(string &str) {
	LTrim(str);
	RTrim(str);
}

string StringUtil::Replace(string source, const string &from, const string &to) {
	if (from.empty()) {
		throw InternalException("Invalid argument to StringUtil::Replace - empty FROM");
	}
	idx_t start_pos = 0;
	while ((start_pos = source.find(from, start_pos)) != string::npos) {
		source.replace(start_pos, from.length(), to);
		start_pos += to.length();
	}
	return source;
}

vector<string> StringUtil::Split(const string &str, char delimiter) {
	std::stringstream ss(str);
	vector<string> lines;
	string temp;
	while (std::getline(ss, temp, delimiter)) {
		lines.push_back(temp);
	}
	return lines;
}

vector<string> StringUtil::Split(const string &input, const string &split) {
	vector<string> splits;
	idx_t last = 0;
	idx_t input_len = input.size();
	idx_t split_len = split.size();
	while (last <= input_len) {
		idx_t next = input.find(split, last);
		if (next == string::npos) {
			next = input_len;
		}
		auto substr = input.substr(last, next - last);
		if (!substr.empty()) {
			splits.push_back(substr);
		}
		last = next + split_len;
	}
	if (splits.empty()) {
		splits.push_back(input);
	}
	return splits;
}

string StringUtil::Join(const vector<string> &input, const string &separator) {
	return Join(input, separator, [](const string &s) { return s; });
}

string StringUtil::Join(const set<string> &input, const string &separator) {
	return Join(input, separator, [](const string &s) { return s; });
}

unordered_map<string, string> StringUtil::ParseJSONMap(const string &json, bool ignore_errors) {
	unordered_map<string, string> result;
	if (json.empty()) {
		return result;
	}
	vector<pair<string, string>> members;
	JSONReader reader(json);
	if (!reader.ReadObjectMembers(members)) {
		if (ignore_errors) {
			return result;
		}
		throw SerializationException("Failed to parse JSON string: %s", json);
	}
	for (auto &member : members) {
		result[member.first] = std::move(member.second);
	}
	return result;
}

string StringUtil::ToJSONMap(const unordered_map<string, string> &map) {
	return HiveWriteJSONObject(vector<pair<string, string>>(map.begin(), map.end()));
}

uint64_t StringUtil::CIHash(std::string_view str) {
	return HiveCIHash(str.data(), str.size());
}

uint64_t StringUtil::CIHash(const char *str, idx_t size) {
	return HiveCIHash(str, size);
}

bool StringUtil::CIEquals(const char *l1, idx_t l1_size, const char *l2, idx_t l2_size) {
	return HiveCIEquals(l1, l1_size, l2, l2_size);
}

bool StringUtil::CILessThan(std::string_view l1, std::string_view l2) {
	return HiveCILessThan(l1.data(), l1.size(), l2.data(), l2.size());
}

string StringUtil::ToString(double value) {
	return Format("%f", value);
}

} // namespace duckdb_hive
