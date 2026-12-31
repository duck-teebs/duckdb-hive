// Run standalone and against libduckdb by scripts/check_pure_layers.sh; against libduckdb the core's own
// implementations of DuckDB behavior are also compared with DuckDB's

#include "hive/core/helpers.hpp"
#include "hive/core/hive_info.hpp"
#include "hive/core/hive_location.hpp"
#include "hive/core/hive_statistics.hpp"
#include "hive/core/hive_timestamp_formats.hpp"
#include "hive/core/hive_types.hpp"
#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

#ifndef HIVE_STANDALONE
#include "duckdb/common/enums/file_compression_type.hpp"
#include "duckdb/common/hive_partitioning.hpp"
#include "hive/core/hive_types_duckdb.hpp"
#include "duckdb/common/types/value.hpp"
#include "utf8proc_wrapper.hpp"
#endif

#include <cstdio>
#include <cstring>
#include <functional>

using namespace HIVE_NAMESPACE;

namespace {

idx_t failures = 0;

void Check(bool condition, const char *expression, int line) {
	if (!condition) {
		fprintf(stderr, "line %d: check failed: %s\n", line, expression);
		failures++;
	}
}

string Printable(const string &input) {
	static constexpr const char *HEX = "0123456789abcdef";
	string result;
	for (auto c : input) {
		auto byte = static_cast<uint8_t>(c);
		if (byte < 0x20 || byte >= 0x7f || c == '\\') {
			result += "\\x";
			result += HEX[byte >> 4];
			result += HEX[byte & 0xF];
		} else {
			result += c;
		}
	}
	return result;
}

void CheckEqual(const string &actual, const string &expected, int line) {
	if (actual != expected) {
		fprintf(stderr, "line %d: expected \"%s\", got \"%s\"\n", line, Printable(expected).c_str(),
		        Printable(actual).c_str());
		failures++;
	}
}

#define CHECK(x)          Check((x), #x, __LINE__)
#define CHECK_EQUAL(a, b) CheckEqual((a), (b), __LINE__)

//! The result of 'f', or the type and message of what it throws
string Outcome(const std::function<string()> &f) {
	try {
		return "[" + f() + "]";
	} catch (std::exception &ex) {
		ErrorData error(ex);
		return "THROW " + Exception::ExceptionTypeToString(error.Type()) + ": " + error.RawMessage();
	}
}

string ParsedInteger(const string &value, int64_t min = NumericLimits<int64_t>::Minimum(),
                     int64_t max = NumericLimits<int64_t>::Maximum()) {
	return Outcome([&] {
		int64_t result = 0;
		return TryParseInteger(value, min, max, result) ? std::to_string(result) : string("false");
	});
}

string FirstCharacter(const string &value) {
	string result;
	return TryFirstCharacter(value, result) ? result : string("false");
}

//! Strings over 'alphabet' of up to 'length' characters
vector<string> Combinations(const string &alphabet, idx_t length) {
	vector<string> result {""};
	idx_t begin = 0;
	for (idx_t i = 0; i < length; i++) {
		auto end = result.size();
		for (idx_t j = begin; j < end; j++) {
			for (auto c : alphabet) {
				result.push_back(result[j] + c);
			}
		}
		begin = end;
	}
	return result;
}

vector<string> IntegerCorpus() {
	auto result = Combinations("019-+._eE x\t", 4);
	for (auto &text : Combinations("05-.e_ ", 6)) {
		result.push_back(text);
	}
	vector<string> extra {"9223372036854775807",
	                      "9223372036854775808",
	                      "-9223372036854775808",
	                      "-9223372036854775809",
	                      "9223372036854775807.4",
	                      "9223372036854775807.5",
	                      "-9223372036854775808.5",
	                      "-9223372036854775807.5",
	                      "922337203685477580.7e1",
	                      "922337203685477580.8e1",
	                      "1e18",
	                      "1e19",
	                      "-1e18",
	                      "9.223372036854775807e18",
	                      "9.223372036854775808e18",
	                      "1.5e-1",
	                      "5e-1",
	                      "4.9e-1",
	                      "-5e-1",
	                      "15e-1",
	                      "25e-1",
	                      "-25e-1",
	                      "1e-32768",
	                      "1e-32769",
	                      "1e32767",
	                      "0e32767",
	                      "1e+2",
	                      "1e2.",
	                      "1e2.5",
	                      "1e2 ",
	                      "1e 2",
	                      "1e1_0",
	                      "1.05",
	                      "1.10",
	                      "1.50",
	                      "1.95",
	                      "1.100",
	                      "1.0500",
	                      "1.499999999999999999999999999",
	                      "1.500000000000000000000000001",
	                      "0.5",
	                      ".5",
	                      "-.5",
	                      "5.",
	                      "1_000",
	                      "1__000",
	                      "_1",
	                      "1_",
	                      "1._5",
	                      "1.5_5",
	                      "0x",
	                      "0x10",
	                      "0X1f",
	                      "0xFF",
	                      "0xff_ff",
	                      "0x_1",
	                      "0x1_",
	                      "0x7fffffffffffffff",
	                      "0x8000000000000000",
	                      "-0x10",
	                      "+0x10",
	                      " 0x10",
	                      "0x10 ",
	                      "0b",
	                      "0b101",
	                      "0B1_1",
	                      "0b2",
	                      "0b" + string(63, '1'),
	                      "0b1" + string(63, '0'),
	                      "00x1",
	                      "0001",
	                      "-0",
	                      "+0",
	                      "- 1",
	                      "+",
	                      "-",
	                      " ",
	                      " \t\n\v\f\r1\r\f\v\n\t ",
	                      "1\x00",
	                      string("1\0", 2),
	                      "1 1",
	                      "\xc2\xa0"
	                      "1",
	                      "\xff",
	                      "1\xff",
	                      "\xe2\x82",
	                      "\xc0\x80",
	                      "\xed\xa0\x80",
	                      "\xf4\x90\x80\x80",
	                      "\xc3\xa4",
	                      "\xef\xbc\x91",
	                      "1" + string(40, '0'),
	                      "0." + string(40000, '9'),
	                      string(70, ' ') + "7"};
	result.insert(result.end(), extra.begin(), extra.end());
	return result;
}

vector<string> UTF8Corpus() {
	vector<string> result;
	for (idx_t i = 0; i < 65536; i++) {
		result.push_back(string(1, static_cast<char>(i >> 8)) + static_cast<char>(i & 0xFF));
	}
	for (idx_t lead = 0xE0; lead < 0x100; lead++) {
		for (idx_t second = 0x70; second < 0xD0; second++) {
			for (uint8_t third : {0x00, 0x41, 0x7F, 0x80, 0x8F, 0x90, 0xBF, 0xC0, 0xFF}) {
				result.push_back(string(1, static_cast<char>(lead)) + static_cast<char>(second) +
				                 static_cast<char>(third));
			}
		}
	}
	for (idx_t lead = 0xF0; lead < 0x100; lead++) {
		for (uint8_t second : {0x80, 0x8F, 0x90, 0xBF}) {
			for (uint8_t third : {0x41, 0x80, 0xBF}) {
				for (uint8_t fourth : {0x41, 0x80, 0xBF, 0xC0}) {
					string text {static_cast<char>(lead), static_cast<char>(second), static_cast<char>(third),
					             static_cast<char>(fourth)};
					result.push_back(text);
					result.push_back("a" + text + "b");
					result.push_back(text.substr(0, 3));
				}
			}
		}
	}
	result.push_back(string(100, 'a') + "\xc3");
	result.push_back(string(100, 'a') + "\xc3\xa4" + string(100, 'b'));
	result.push_back(string(64, 'a') + "\x80" + string(64, 'b'));
	return result;
}

string UTF8Outcome(const string &value) {
	string message;
	return CheckUTF8(value, "x", message) ? "valid" : message;
}

void TestHelpers() {
	CHECK_EQUAL(ParsedInteger("42"), "[42]");
	CHECK_EQUAL(ParsedInteger(" -7 "), "[-7]");
	CHECK_EQUAL(ParsedInteger("1.5"), "[2]");
	CHECK_EQUAL(ParsedInteger("-2.5"), "[-3]");
	CHECK_EQUAL(ParsedInteger("1e3"), "[1000]");
	CHECK_EQUAL(ParsedInteger("0x1F"), "[31]");
	CHECK_EQUAL(ParsedInteger("0b101"), "[5]");
	CHECK_EQUAL(ParsedInteger("1_000"), "[1000]");
	CHECK_EQUAL(ParsedInteger(""), "[false]");
	CHECK_EQUAL(ParsedInteger("abc"), "[false]");
	CHECK_EQUAL(ParsedInteger("9223372036854775808"), "[false]");
	CHECK_EQUAL(ParsedInteger("128", -128, 127), "[false]");
	CHECK_EQUAL(ParsedInteger("-128", -128, 127), "[-128]");
	CHECK_EQUAL(ParsedInteger("\xff"),
	            "THROW Invalid Input: Invalid unicode (byte sequence mismatch) detected in value "
	            "construction");
	CHECK_EQUAL(ParsedInteger("\xed\xa0\x80"), "THROW Invalid Input: Invalid unicode detected in value construction");

	CHECK_EQUAL(FirstCharacter(""), "false");
	CHECK_EQUAL(FirstCharacter("ab"), "a");
	CHECK_EQUAL(FirstCharacter("\xc3\xa4x"), "\xc3\xa4");
	CHECK_EQUAL(FirstCharacter("\xe2\x82\xac"), "\xe2\x82\xac");
	CHECK_EQUAL(FirstCharacter("\xf0\x9f\x98\x80!"), "\xf0\x9f\x98\x80");
	CHECK_EQUAL(FirstCharacter(string("\0x", 2)), string("\0", 1));
	CHECK_EQUAL(FirstCharacter("a\xff"), "false");
	CHECK_EQUAL(FirstCharacter("\xc3"), "false");

	CHECK_EQUAL(UTF8Outcome("\xc3\xa4"), "valid");
	CHECK_EQUAL(UTF8Outcome("\xc0\x80"), "Invalid unicode detected in x");
	CHECK_EQUAL(UTF8Outcome("\xf4\x90\x80\x80"), "Invalid unicode detected in x");
	CHECK_EQUAL(UTF8Outcome("\xe2\x82"), "Invalid unicode (byte sequence mismatch) detected in x");
	CHECK_EQUAL(UTF8Outcome("\xe2\x28\xa1"), "Invalid unicode (byte sequence mismatch) detected in x");
	CHECK_EQUAL(UTF8Outcome("\xf8\x88\x80\x80\x80"), "Invalid unicode (byte sequence mismatch) detected in x");
}

vector<string> PartitionValueCorpus() {
	vector<string> result;
	for (idx_t i = 0; i < 65536; i++) {
		result.push_back(string(1, static_cast<char>(i >> 8)) + static_cast<char>(i & 0xFF));
	}
	for (idx_t i = 0; i < 256; i++) {
		result.push_back(string(1, static_cast<char>(i)));
		result.push_back("a" + string(1, static_cast<char>(i)) + "b");
	}
	vector<string> extra {"",
	                      "plain",
	                      "a b",
	                      "a+b",
	                      "a/b",
	                      "a\\b",
	                      "k=v",
	                      "100%",
	                      "%",
	                      "%%",
	                      "%4",
	                      "%41",
	                      "%%41",
	                      "%4g",
	                      "%g4",
	                      "%2F",
	                      "%2f",
	                      "%3D",
	                      "%00",
	                      "a%20b",
	                      "%C3%A4",
	                      "%c3%a4",
	                      "%C3",
	                      "%C3%",
	                      "%C3%A",
	                      "%FF",
	                      "%ED%A0%80",
	                      "%F0%9F%98%80",
	                      "%E2%82%AC%",
	                      "x%41",
	                      "%41%",
	                      "\xc3\xa4",
	                      "\xe2\x82\xac \xf0\x9f\x98\x80",
	                      "\xff",
	                      "\xc3",
	                      "line\nbreak\r\t",
	                      "quote\"'`",
	                      "#?&*[]{}()<>|^$!@,;:",
	                      "..",
	                      ".",
	                      "-_~.",
	                      "__HIVE_DEFAULT_PARTITION__",
	                      "__hive_default_partition__",
	                      "__Hive_Default_Partition__",
	                      "__HIVE_DEFAULT_PARTITION",
	                      "__HIVE_DEFAULT_PARTITION__x",
	                      " __HIVE_DEFAULT_PARTITION__",
	                      "%5F_HIVE_DEFAULT_PARTITION__",
	                      "%5f_hive_default_partition__",
	                      "NULL",
	                      "null",
	                      string(1000, '%'),
	                      string(3000, 'a') + "/" + string(3000, '\xc3')};
	result.insert(result.end(), extra.begin(), extra.end());
	return result;
}

void TestLocation() {
	CHECK_EQUAL(ComparableLocation("S3A://Bucket/key//"), "s3://Bucket/key");
	CHECK_EQUAL(ComparableLocation("s3n://b/k"), "s3://b/k");
	CHECK_EQUAL(ComparableLocation("S3://b/k/"), "s3://b/k");
	CHECK_EQUAL(ComparableLocation("gs://b/k/"), "gs://b/k");
	CHECK_EQUAL(ComparableLocation("/"), "");
	CHECK_EQUAL(ComparableLocation("s3"), "s3");
	CHECK(LocationsOverlap("s3://b/t", "s3://b/t/p=1"));
	CHECK(LocationsOverlap("s3://b/t/p=1", "s3://b/t"));
	CHECK(LocationsOverlap("s3://b/t", "s3://b/t"));
	CHECK(!LocationsOverlap("s3://b/t", "s3://b/t2"));

	CHECK_EQUAL(HivePartitionEscape("a b/c=d%\xc3\xa4-_~.Z9"), "a%20b%2Fc%3Dd%25%C3%A4-_~.Z9");
	CHECK_EQUAL(HivePartitionEscape(string("\0\x7f", 2)), "%00%7F");
	CHECK_EQUAL(HivePartitionEscapeValue("__HIVE_DEFAULT_PARTITION__"), "%5F_HIVE_DEFAULT_PARTITION__");
	CHECK_EQUAL(HivePartitionEscapeValue("__hive_default_partition__"), "%5F_hive_default_partition__");
	CHECK_EQUAL(HivePartitionEscapeValue("__HIVE_DEFAULT_PARTITION__ "), "__HIVE_DEFAULT_PARTITION__%20");
	CHECK_EQUAL(HivePartitionUnescape("a%20b%2fc%3D%C3%A4%c3%a4"), "a b/c=\xc3\xa4\xc3\xa4");
	CHECK_EQUAL(HivePartitionUnescape("%%41%4%4g%"), "%A%4%4g%");
	CHECK_EQUAL(HivePartitionUnescape("+"), "+");
	CHECK_EQUAL(HivePartitionUnescape("%00"), string("\0", 1));
	CHECK_EQUAL(Outcome([] { return HivePartitionUnescape("x%FF"); }),
	            "THROW Invalid Input: Failed to decode string \"x%FF\" using URL decoding - decoded value is invalid "
	            "UTF8");
	CHECK_EQUAL(Outcome([] { return HivePartitionUnescape("%C3"); }),
	            "THROW Invalid Input: Failed to decode string \"%C3\" using URL decoding - decoded value is invalid "
	            "UTF8");
	CHECK_EQUAL(Outcome([] { return HivePartitionUnescape("\xff"); }),
	            "THROW Invalid Input: Failed to decode string \"\xff\" using URL decoding - decoded value is invalid "
	            "UTF8");
	CHECK_EQUAL(Outcome([] { return HivePartitionUnescape("100%"); }), "[100%]");

	CHECK_EQUAL(HivePartitionComponent("dt", "2024-01-01 10:00"), "dt=2024-01-01%2010%3A00");
	CHECK_EQUAL(HivePartitionComponent("a b", "__HIVE_DEFAULT_PARTITION__"), "a%20b=__HIVE_DEFAULT_PARTITION__");
	CHECK_EQUAL(HivePartitionComponent("k", "__hive_default_partition__"), "k=%5F_hive_default_partition__");
	CHECK_EQUAL(HivePartitionComponent("k", ""), "k=");
	CHECK_EQUAL(HivePartitionComponent("", "="), "=%3D");
	for (auto &value : PartitionValueCorpus()) {
		string message;
		if (!CheckUTF8(value, "x", message)) {
			continue;
		}
		string key;
		string parsed;
		CHECK(ParseHivePartitionComponent(HivePartitionComponent(value, value), key, parsed));
		CHECK_EQUAL(key, value);
		CHECK_EQUAL(parsed, value);
	}
	string key;
	string value;
	CHECK(!ParseHivePartitionComponent("novalue", key, value));
	CHECK(ParseHivePartitionComponent("k%3D=v=w%2F", key, value));
	CHECK_EQUAL(key + "|" + value, "k=|v=w/");
	CHECK(ParseHivePartitionComponent("=", key, value));
	CHECK_EQUAL(key + "|" + value, "|");
	CHECK_EQUAL(Outcome([&] { return std::to_string(ParseHivePartitionComponent("k=%FF", key, value)); }),
	            "THROW Invalid Input: Failed to decode string \"%FF\" using URL decoding - decoded value is invalid "
	            "UTF8");

	CHECK(IsDataFilePath("s3://b/t/p=1/f.parquet", "s3://b/t"));
	CHECK(IsDataFilePath("s3a://b/t/p=1/f.parquet", "S3://b/t/"));
	CHECK(!IsDataFilePath("s3://b/t", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t/", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t2/f", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t/_SUCCESS", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t/.hidden/f", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t/p=1/_tmp/f", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t//f", "s3://b/t"));
	CHECK(!IsDataFilePath("s3://b/t/p=1_$folder$", "s3://b/t"));
	CHECK(IsDataFilePath("s3://b/_t/f", "s3://b/_t"));
	CHECK(IsDataFilePath("/tmp/w/t/f_1", "/tmp/w/t/"));
}

vector<string> TypeCorpus() {
	vector<string> primitives {"boolean",
	                           "BOOL",
	                           "tinyint",
	                           "smallint",
	                           "int",
	                           "Integer",
	                           "bigint",
	                           "long",
	                           "float",
	                           "real",
	                           "double",
	                           "string",
	                           "binary",
	                           "date",
	                           "time",
	                           "timestamp",
	                           "TimestampTZ",
	                           "timestamp with time zone",
	                           "timestamp_with_local_time_zone",
	                           "uuid",
	                           "variant",
	                           "varchar",
	                           "varchar(10)",
	                           "char( 3 )",
	                           "CHAR(0)",
	                           "varchar()",
	                           "varchar(x)",
	                           "decimal",
	                           "decimal(10)",
	                           "decimal(10,2)",
	                           "DECIMAL( 38 , 38 )",
	                           "numeric(5,0)",
	                           "decimal(39)",
	                           "decimal(0)",
	                           "decimal(3,4)",
	                           "decimal(-1)",
	                           "decimal(99999999999999999999)",
	                           "decimal(10,)",
	                           "decimal(,2)",
	                           "interval",
	                           "void",
	                           "",
	                           "  ",
	                           "int ",
	                           "\tint\n",
	                           "in t",
	                           "int>",
	                           "<int>",
	                           "int,int",
	                           "json",
	                           "array",
	                           "map",
	                           "struct"};
	vector<string> result = primitives;
	for (auto &primitive : primitives) {
		result.push_back("array<" + primitive + ">");
		result.push_back("ARRAY < " + primitive + " >");
		result.push_back("map<string," + primitive + ">");
		result.push_back("map<" + primitive + ",int>");
		result.push_back("struct<a:" + primitive + ">");
		result.push_back("struct<a:" + primitive + ",b:int>");
	}
	for (string field : {"a", "A", "`a b`", "``", "`x`", "a b", "1a", "a.b", "`a:b`", "`a,b`", "`unterminated",
	                     " spaced ", "B", "\xc3\xa4", "\xc3\x84"}) {
		result.push_back("struct<" + field + ":int>");
		result.push_back("struct<" + field + ":int," + field + ":string>");
		result.push_back("struct< " + field + " : int , b : array<int> >");
		result.push_back("array<struct<" + field + ":map<string,struct<" + field + ":int>>>>");
	}
	vector<string> malformed {"array<>",
	                          "array<int",
	                          "array<int>>",
	                          "map<int>",
	                          "map<int,int,int>",
	                          "struct<>",
	                          "struct<a>",
	                          "struct<a:>",
	                          "struct<:int>",
	                          "struct<a:int,>",
	                          "struct<a:int;b:int>",
	                          "array(int)",
	                          "array<int>x",
	                          "map<array<int>,int>",
	                          "struct<a:int>>",
	                          "struct<`a`b:int>",
	                          "struct<a:int b:int>",
	                          "array<varchar(5)>",
	                          "array< decimal( 4 , 2 ) >",
	                          "uniontype<int,string>",
	                          string(2000, '<'),
	                          "array<" + string(1, '\0') + ">"};
	result.insert(result.end(), malformed.begin(), malformed.end());
	return result;
}

const char *TypeIdName(HiveTypeId id) {
	static const char *NAMES[] = {"BOOLEAN", "TINYINT", "SMALLINT", "INTEGER", "BIGINT", "FLOAT",     "DOUBLE",
	                              "DECIMAL", "STRING",  "BINARY",   "DATE",    "TIME",   "TIMESTAMP", "TIMESTAMP_TZ",
	                              "UUID",    "VARIANT", "ARRAY",    "MAP",     "STRUCT"};
	return NAMES[static_cast<uint8_t>(id)];
}

string Describe(const HiveType &type) {
	string result = TypeIdName(type.id);
	if (type.id == HiveTypeId::DECIMAL) {
		result += "(" + std::to_string(type.width) + "," + std::to_string(type.scale) + ")";
	}
	if (type.children.empty()) {
		return result;
	}
	result += "<";
	for (idx_t i = 0; i < type.children.size(); i++) {
		result += i > 0 ? "," : "";
		result += i < type.field_names.size() ? "'" + type.field_names[i] + "':" : "";
		result += Describe(type.children[i]);
	}
	return result + ">";
}

string ParsedType(const string &type) {
	return Outcome([&] { return Describe(HiveType::Parse(type)); });
}

void TestTypes() {
	CHECK_EQUAL(ParsedType("int"), "[INTEGER]");
	CHECK_EQUAL(ParsedType(" BigInt "), "[BIGINT]");
	CHECK_EQUAL(ParsedType("long"), "[BIGINT]");
	CHECK_EQUAL(ParsedType("char(3)"), "[STRING]");
	CHECK_EQUAL(ParsedType("decimal"), "[DECIMAL(10,0)]");
	CHECK_EQUAL(ParsedType("numeric(38, 38)"), "[DECIMAL(38,38)]");
	CHECK_EQUAL(ParsedType("timestamp_with_local_time_zone"), "[TIMESTAMP_TZ]");
	CHECK_EQUAL(ParsedType("array<map<string,array<int>>>"), "[ARRAY<MAP<STRING,ARRAY<INTEGER>>>]");
	CHECK_EQUAL(ParsedType("struct<a b:int, `c:d`:struct<``:binary>>"),
	            "[STRUCT<'a b':INTEGER,'c:d':STRUCT<'':BINARY>>]");
	CHECK_EQUAL(ParsedType("struct< x :int>"), "[STRUCT<'x':INTEGER>]");
	CHECK_EQUAL(ParsedType("decimal(39)"), "THROW Invalid Input: Unsupported decimal type 'decimal(39)' in Hive type");
	CHECK_EQUAL(ParsedType("decimal(3,4)"),
	            "THROW Invalid Input: Unsupported decimal type 'decimal(3,4)' in Hive type");
	CHECK_EQUAL(ParsedType("decimal(10,)"),
	            "THROW Invalid Input: Expected a number in Hive type 'decimal(10,)' at position 11");
	CHECK_EQUAL(ParsedType("array<int"), "THROW Invalid Input: Expected '>' in Hive type 'array<int' at position 9");
	CHECK_EQUAL(ParsedType("int x"),
	            "THROW Invalid Input: Unexpected trailing characters in Hive type 'int x' at position 4");
	CHECK_EQUAL(ParsedType(""), "THROW Invalid Input: Expected a type name in Hive type '' at position 0");
	CHECK_EQUAL(ParsedType("struct<:int>"),
	            "THROW Invalid Input: Expected a field name in Hive type 'struct<:int>' at position 7");
	CHECK_EQUAL(ParsedType("struct<`a:int>"),
	            "THROW Invalid Input: Unterminated quoted identifier in Hive type 'struct<`a:int>'");
	CHECK_EQUAL(ParsedType("array<Interval>"),
	            "THROW Not implemented: Hive type 'interval' (in 'array<Interval>') is not supported");
	CHECK(ParsedType("decimal(99999999999999999999)").find("THROW") == 0);

	CHECK(HiveType::SameColumnType("int", "INTEGER"));
	CHECK(HiveType::SameColumnType("varchar(5)", "string"));
	CHECK(HiveType::SameColumnType("decimal", "decimal(10,0)"));
	CHECK(HiveType::SameColumnType("struct<a:int>", "struct<A:int>"));
	CHECK(HiveType::SameColumnType("struct<\xc3\xa4:int>", "struct<\xc3\xa4:int>"));
	CHECK(!HiveType::SameColumnType("struct<\xc3\xa4:int>", "struct<\xc3\x84:int>"));
	CHECK(HiveType::SameColumnType("map<string,int>", "MAP < varchar(1) , integer >"));
	CHECK(!HiveType::SameColumnType("int", "bigint"));
	CHECK(!HiveType::SameColumnType("decimal(10,2)", "decimal(10,3)"));
	CHECK(!HiveType::SameColumnType("struct<a:int>", "struct<b:int>"));
	CHECK(!HiveType::SameColumnType("struct<a:int>", "struct<a:int,b:int>"));
	CHECK(!HiveType::SameColumnType("array<int>", "map<int,int>"));
	CHECK(HiveType::SameColumnType("uniontype<int, string>", "UNIONTYPE<int,string>"));
	CHECK(!HiveType::SameColumnType("uniontype<int,string>", "uniontype<string,int>"));
	CHECK(!HiveType::SameColumnType("int", "int x"));
}

HiveTableInfo TextTable(const string &serde, const unordered_map<string, string> &serde_parameters) {
	HiveTableInfo table;
	table.schema_name = "db";
	table.name = "t";
	table.location = "s3://b/t";
	table.input_format = "org.apache.hadoop.mapred.TextInputFormat";
	table.serde_library = serde;
	table.serde_parameters = serde_parameters;
	table.columns = {{"a", "int", "", HiveSortOrder::UNSORTED}, {"b", "string", "", HiveSortOrder::UNSORTED}};
	return table;
}

const char *LAZY_SIMPLE = "org.apache.hadoop.hive.serde2.lazy.LazySimpleSerDe";
const char *OPEN_CSV = "org.apache.hadoop.hive.serde2.OpenCSVSerde";

string Delimiter(const unordered_map<string, string> &serde_parameters, const char *serde = LAZY_SIMPLE) {
	return Outcome([&] { return TextTable(serde, serde_parameters).GetFieldDelimiter(); });
}

string TextCodec(const string &codec) {
	auto table = TextTable(LAZY_SIMPLE, {});
	table.parameters["write.compression"] = codec;
	return Outcome([&] { return table.GetCodec(HiveFileFormat::CSV); });
}

string TextSupport(const HiveTableInfo &table, HiveFileFormat format = HiveFileFormat::CSV) {
	return Outcome([&] {
		table.CheckTextSerdeSupported(format);
		return string("ok");
	});
}

void TestTableInfo() {
	CHECK_EQUAL(Delimiter({}), "[\x01]");
	CHECK_EQUAL(Delimiter({{"field.delim", ","}}), "[,]");
	CHECK_EQUAL(Delimiter({{"field.delim", "9"}}), "[\t]");
	CHECK_EQUAL(Delimiter({{"field.delim", "44"}}), "[,]");
	CHECK_EQUAL(Delimiter({{"field.delim", "1.5"}}), "[\x02]");
	CHECK_EQUAL(Delimiter({{"field.delim", "-128"}}),
	            "THROW Not implemented: Hive table 'db.t' has the field delimiter '-128', a byte DuckDB can not split "
	            "fields on; only ASCII delimiters other than NUL and line breaks are supported");
	CHECK_EQUAL(Delimiter({{"field.delim", "128"}}), "[1]");
	CHECK_EQUAL(Delimiter({{"field.delim", "|;"}}), "[|]");
	CHECK_EQUAL(Delimiter({{"serialization.format", "|"}}), "[|]");
	CHECK_EQUAL(Delimiter({{"field.delim", "\n"}}),
	            "THROW Not implemented: Hive table 'db.t' has the field delimiter '\n', a byte DuckDB can not split "
	            "fields on; only ASCII delimiters other than NUL and line breaks are supported");
	CHECK_EQUAL(Delimiter({{"field.delim", "\xc3\xa4"}}).substr(0, 21), "THROW Not implemented");
	CHECK_EQUAL(Delimiter({{"field.delim", "\xff"}}),
	            "THROW Invalid Input: Invalid unicode (byte sequence mismatch) detected in value construction");
	CHECK_EQUAL(Delimiter({}, OPEN_CSV), "[,]");
	CHECK_EQUAL(Delimiter({{"separatorChar", "\xc3\xa4x"}}, OPEN_CSV), "[\xc3\xa4]");
	CHECK_EQUAL(Delimiter({{"separatorChar", "\xff"}}, OPEN_CSV),
	            "THROW Invalid Input: Hive table 'db.t' has an invalid 'separatorChar' of '\xff', expected text");

	auto skip = TextTable(LAZY_SIMPLE, {{"skip.header.line.count", " 2 "}});
	CHECK(skip.GetHeaderLineCount() == 2);
	skip.parameters["skip.header.line.count"] = "1e3";
	CHECK(skip.GetHeaderLineCount() == 1000);
	skip.parameters["skip.header.line.count"] = "-1";
	CHECK_EQUAL(Outcome([&] { return std::to_string(skip.GetHeaderLineCount()); }),
	            "THROW Invalid Input: Hive table 'db.t' has an invalid 'skip.header.line.count' of '-1', expected a "
	            "non-negative number");
	skip.parameters["skip.header.line.count"] = "2147483648";
	CHECK(Outcome([&] { return std::to_string(skip.GetHeaderLineCount()); }).find("THROW Invalid Input") == 0);

	CHECK_EQUAL(TextCodec(""), "[]");
	CHECK_EQUAL(TextCodec("GZIP"), "[gzip]");
	CHECK_EQUAL(TextCodec("zstd"), "[zstd]");
	CHECK_EQUAL(TextCodec("None"), "[]");
	CHECK_EQUAL(TextCodec("auto"), "[]");
	CHECK_EQUAL(TextCodec("SNAPPY"), "THROW Not implemented: Can not write to Hive table 'db.t': it records snappy "
	                                 "compression, DuckDB writes only gzip and zstd compressed csv and json files");
	auto codecs = TextTable(LAZY_SIMPLE, {});
	codecs.parameters = {{"compressionType", "gzip"}};
	CHECK_EQUAL(codecs.GetCodec(HiveFileFormat::JSON), "gzip");
	codecs.parameters = {{"write_compression", "ZSTD"}, {"compressionType", "gzip"}};
	CHECK_EQUAL(codecs.GetCodec(HiveFileFormat::CSV), "zstd");
	CHECK_EQUAL(codecs.GetCodec(HiveFileFormat::AVRO), "zstandard");
	CHECK_EQUAL(codecs.GetCodec(HiveFileFormat::PARQUET), "zstd");
	codecs.parameters = {{"parquet.compression", "NONE"}, {"avro.output.codec", "lz4"}};
	CHECK_EQUAL(codecs.GetCodec(HiveFileFormat::PARQUET), "uncompressed");
	CHECK(Outcome([&] { return codecs.GetCodec(HiveFileFormat::AVRO); }).find("THROW Not implemented") == 0);

	auto csv = TextTable(OPEN_CSV, {{"separatorChar", ";"}, {"quoteChar", "'"}});
	auto options = csv.GetCSVOptions();
	CHECK_EQUAL(options.delimiter + options.quote + options.escape + options.field_escape, ";''\\");
	CHECK_EQUAL(options.null_string, "\n");
	CHECK(options.serde == HiveSerDe::OPEN_CSV && !options.null_for_invalid_data);
	CHECK(options == csv.GetCSVOptions());
	csv.serde_parameters["escapeChar"] = "\\";
	CHECK(csv.GetCSVOptions() != options);
	auto lazy = TextTable(LAZY_SIMPLE, {{"field.delim", "\t"}, {"timestamp.formats", "yyyy/MM/dd,millis"}});
	auto lazy_options = lazy.GetCSVOptions();
	CHECK_EQUAL(lazy_options.null_string, "\\N");
	CHECK(lazy_options.timestamp_millis && lazy_options.timestamp_formats.size() == 1);
	CHECK_EQUAL(TextSupport(lazy), "[ok]");
	lazy.columns.push_back({"c", "array<int>", "", HiveSortOrder::UNSORTED});
	CHECK_EQUAL(TextSupport(lazy), "THROW Not implemented: Hive table 'db.t' has the nested column 'c' (array<int>), "
	                               "stored with collection delimiters, which DuckDB can not read or write");
	CHECK_EQUAL(TextSupport(TextTable(LAZY_SIMPLE, {{"escape.delim", "\x01"}})),
	            "THROW Not implemented: Hive table 'db.t' has its field delimiter as 'escape.delim', which DuckDB can "
	            "not read or write");
	CHECK_EQUAL(TextSupport(TextTable(LAZY_SIMPLE, {{"serialization.encoding", "latin1"}})),
	            "THROW Not implemented: Hive table 'db.t' has the 'serialization.encoding' 'latin1' (DuckDB reads "
	            "UTF-8), which DuckDB can not read or write");
	CHECK_EQUAL(TextSupport(TextTable(LAZY_SIMPLE, {{"skip.footer.line.count", "1"}})),
	            "THROW Not implemented: Hive table 'db.t' has 'skip.footer.line.count' set, which DuckDB can not read "
	            "or write");
	CHECK_EQUAL(TextSupport(TextTable(LAZY_SIMPLE, {{"skip.header.line.count", "1"}}), HiveFileFormat::JSON),
	            "THROW Not implemented: Hive table 'db.t' has 'skip.header.line.count' set on JSON files, which DuckDB "
	            "can not read or write");
	CHECK_EQUAL(TextSupport(TextTable(OPEN_CSV, {{"quoteChar", "\xc3\xa4"}})),
	            "THROW Not implemented: Hive table 'db.t' has a quoteChar or escapeChar of more than one byte, which "
	            "DuckDB can not read or write");

	auto json = TextTable("org.openx.data.jsonserde.JsonSerDe", {{"ignore.malformed.json", "TRUE"},
	                                                             {"case.insensitive", "false"},
	                                                             {"mapping.b", "x"},
	                                                             {"mapping.a", "y"},
	                                                             {"dots.in.keys", "true"}});
	auto json_options = json.GetJSONOptions();
	CHECK(json_options.ignore_errors && !json_options.case_insensitive_keys);
	CHECK_EQUAL(StringUtil::Join(json_options.unsupported_properties, ","), "dots.in.keys,mapping.a,mapping.b");
	auto hive_json = TextTable("org.apache.hive.hcatalog.data.JsonSerDe", {{"ignore.malformed.json", "true"}});
	hive_json.parameters["timestamp.formats"] = "yyyy";
	auto hive_json_options = hive_json.GetJSONOptions();
	CHECK(!hive_json_options.ignore_errors && hive_json_options.case_insensitive_keys);
	CHECK_EQUAL(StringUtil::Join(hive_json_options.unsupported_properties, ","), "timestamp.formats");

	auto unknown = TextTable("com.example.CustomSerDe", {});
	CHECK(Outcome([&] {
		      return HiveFileFormatToString(unknown.GetFileFormat());
	      }).find("THROW Not implemented: Hive table 'db.t' uses SerDe 'com.example.CustomSerDe'") == 0);
	CHECK(HiveFileFormatFromString("PARQUET") == HiveFileFormat::PARQUET);
	CHECK_EQUAL(Outcome([] { return HiveFileFormatToString(HiveFileFormatFromString("orc")); }),
	            "THROW Binder: Unknown Hive file format 'orc', expected 'parquet', 'csv', 'json' or 'avro'");
	CHECK(HiveTableTypeFromString("virtual_view") == HiveTableType::VIRTUAL_VIEW);
	CHECK(HiveTableTypeFromString("MANAGED_TABLE") == HiveTableType::OTHER);

	HiveTableInfo iceberg;
	iceberg.parameters = {{"TABLE_TYPE", "iceberg"}};
	CHECK_EQUAL(iceberg.GetFormat().ToString(), "ICEBERG");
	HiveTableInfo hudi;
	hudi.input_format = "org.apache.hudi.hadoop.HoodieParquetInputFormat";
	CHECK_EQUAL(hudi.GetFormat().Describe(hudi),
	            "HUDI (input format 'org.apache.hudi.hadoop.HoodieParquetInputFormat')");
	HiveTableInfo none;
	none.hive_table_type = "GOVERNED";
	CHECK_EQUAL(none.GetFormat().Describe(none), "UNKNOWN (table type 'GOVERNED')");
	CHECK(TextTable(LAZY_SIMPLE, {}).GetFormat().IsWritable(TextTable(LAZY_SIMPLE, {}), HiveFileFormat::CSV));
	CHECK(!TextTable(LAZY_SIMPLE, {}).GetFormat().IsWritable(TextTable(LAZY_SIMPLE, {}), HiveFileFormat::PARQUET));
	CHECK(MetastoreTableFormat::IsParameter("Metadata_Location"));

	HiveTableInfo create;
	create.file_format = HiveFileFormat::CSV;
	create.serde_library = OPEN_CSV;
	create.serde_parameters = {{"separatorChar", "|"}};
	create.description = "about";
	auto created = create.ForCreate();
	CHECK(created.table_type == HiveTableType::EXTERNAL_TABLE && created.parameters["delimiter"] == "|");
	CHECK(created.parameters["comment"] == "about" && created.parameters["EXTERNAL"] == "TRUE");

	HiveTableInfo bucketed;
	bucketed.bucket_columns = {"a", "b"};
	bucketed.number_of_buckets = 4;
	bucketed.sort_columns = {{"a", "", "", HiveSortOrder::DESCENDING}};
	CHECK(bucketed.IsBucketed());
	CHECK_EQUAL(bucketed.DescribeBucketing(), "clustered by (a, b) into 4 buckets, sorted by (a DESC)");

	HivePartitionInfo partition;
	partition.partition_columns = {{"B", "varchar(3)", "", HiveSortOrder::UNSORTED},
	                               {"a", "bigint", "", HiveSortOrder::UNSORTED}};
	auto columns = TextTable(LAZY_SIMPLE, {}).columns;
	CHECK(partition.FindColumnTypeMismatch(columns, false) == optional_idx(0));
	CHECK(partition.FindColumnTypeMismatch(columns, true) == optional_idx(0));
	partition.partition_columns[1].type = "INTEGER";
	CHECK(!partition.FindColumnTypeMismatch(columns, false).IsValid());
	CHECK(partition.FindPartitionColumn(columns, 1, false)->type == "varchar(3)");

	HiveViewInfo view;
	view.database_name = "db";
	view.secure = true;
	unordered_map<string, string> view_parameters {{"duckdb_view_column_alias_list", "true"}, {"keep", "1"}};
	view.SetParameters(view_parameters);
	CHECK(view_parameters.size() == 5 && view_parameters["duckdb_view_secure"] == "true" &&
	      !view_parameters.count("duckdb_view_column_alias_list"));
}

void TestStatistics() {
	auto stats = HiveBasicStatistics::FromParameters(
	    {{"COLUMN_STATS_ACCURATE", R"({"BASIC_STATS":"true","COLUMN_STATS":{"a":"true","B":"TRUE","c":"false"}})"},
	     {"numRows", "12"},
	     {"totalSize", "100"}});
	CHECK(stats.claimed);
	CHECK(stats.row_count == optional_idx(12));
	CHECK_EQUAL(StringUtil::Join(stats.AccurateColumns({"A", "b", "c", "d"}), ","), "A,b");
	auto stale = HiveBasicStatistics::FromParameters(
	    {{"COLUMN_STATS_ACCURATE", "true"}, {"numRows", "0"}, {"totalSize", "100"}});
	CHECK(stale.claimed && !stale.row_count.IsValid());
	auto trino = HiveBasicStatistics::FromParameters({{"STATS_GENERATED_VIA_STATS_TASK", "x"}, {"numRows", "3"}});
	CHECK(trino.row_count == optional_idx(3));
	for (auto rows : {"-1", "1x", "", "99999999999999999999"}) {
		auto invalid = HiveBasicStatistics::FromParameters({{"COLUMN_STATS_ACCURATE", "true"}, {"numRows", rows}});
		CHECK(invalid.claimed && !invalid.row_count.IsValid());
	}
	auto unvouched = HiveBasicStatistics::FromParameters({{"numRows", "5"}});
	CHECK(unvouched.claimed && !unvouched.row_count.IsValid());
	auto broken = HiveBasicStatistics::FromParameters({{"COLUMN_STATS_ACCURATE", "{not json"}, {"numRows", "5"}});
	CHECK(broken.claimed && !broken.row_count.IsValid() && broken.accurate_columns.empty());
	unordered_map<string, string> parameters {{"numRows", "1"}, {"totalSize", "2"}, {"other", "3"}};
	HiveBasicStatistics::Withdraw(parameters);
	CHECK(parameters.size() == 1 && parameters.count("other"));
	CHECK(HiveBasicStatistics::Parameters().size() == 6);
}

void TestTimestampFormats() {
	auto formats = HiveTimestampFormats::Parse("yyyy-MM-dd HH:mm:ss.SSS,millis,dd/MM/yy,HH:mm,yyyy'T''x'\\,EEEE");
	CHECK(formats.millis);
	CHECK_EQUAL(StringUtil::Join(formats.strptime_formats, "|"), "%Y-%m-%d %H:%M:%S.%g|%d/%m/%y|%YT'x,%A");
	string result;
	CHECK(JodaPatternToStrptime("yyyy MMM MMMM E a hh '%'", result));
	CHECK_EQUAL(result, "%Y %b %B %a %p %I %%");
	CHECK(!JodaPatternToStrptime("yyyy-MM-dd Z", result));
	CHECK(!JodaPatternToStrptime("yyyy SS", result));
	CHECK(!JodaPatternToStrptime("MM-dd", result));
	CHECK(!JodaPatternToStrptime("yyyy 'open", result));
	CHECK(HiveTimestampFormats::Parse("").strptime_formats.empty());
}

#ifndef HIVE_STANDALONE
//! DuckDB's VARCHAR to BIGINT cast, as TryParseInteger did it with a Value
string DuckDBParsedInteger(const string &value) {
	return Outcome([&] {
		if (value.empty()) {
			return string("false");
		}
		auto cast = Value(value).DefaultTryCastAs(LogicalType::BIGINT);
		return cast ? std::to_string(cast->GetValue<int64_t>()) : string("false");
	});
}

string DuckDBUTF8Outcome(const string &value) {
	UnicodeInvalidReason reason;
	size_t position;
	if (Utf8Proc::Analyze(value.data(), value.size(), &reason, &position) != UnicodeType::INVALID) {
		return "valid";
	}
	return reason == UnicodeInvalidReason::BYTE_MISMATCH ? "Invalid unicode (byte sequence mismatch) detected in x"
	                                                     : "Invalid unicode detected in x";
}

void TestAgainstDuckDB() {
	idx_t compared = 0;
	for (auto &value : IntegerCorpus()) {
		auto expected = DuckDBParsedInteger(value);
		auto actual = ParsedInteger(value);
		if (actual != expected) {
			fprintf(stderr, "TryParseInteger(\"%s\"): DuckDB %s, core %s\n", Printable(value).c_str(),
			        Printable(expected).c_str(), Printable(actual).c_str());
			failures++;
		}
		compared++;
	}
	for (auto &value : UTF8Corpus()) {
		auto expected = DuckDBUTF8Outcome(value);
		auto actual = UTF8Outcome(value);
		if (actual != expected) {
			fprintf(stderr, "CheckUTF8(\"%s\"): DuckDB %s, core %s\n", Printable(value).c_str(), expected.c_str(),
			        actual.c_str());
			failures++;
		}
		string first;
		auto valid = !value.empty() && Utf8Proc::IsValid(value.data(), value.size());
		if (TryFirstCharacter(value, first) != valid) {
			fprintf(stderr, "TryFirstCharacter(\"%s\") disagrees with Utf8Proc::IsValid\n", Printable(value).c_str());
			failures++;
		} else if (valid) {
			int length;
			Utf8Proc::UTF8ToCodepoint(value.data(), length, value.size());
			CHECK_EQUAL(first, value.substr(0, static_cast<idx_t>(length)));
		}
		compared++;
	}
	for (auto &value : PartitionValueCorpus()) {
		CHECK_EQUAL(HivePartitionEscape(value), HivePartitioning::Escape(value));
		CHECK_EQUAL(HivePartitionEscapeValue(value), HivePartitioning::EscapeValue(value));
		CHECK_EQUAL(Outcome([&] { return HivePartitionUnescape(value); }),
		            Outcome([&] { return HivePartitioning::Unescape(value); }));
		auto component =
		    value == HivePartitioning::DEFAULT_PARTITION_NAME ? value : HivePartitioning::EscapeValue(value);
		CHECK_EQUAL(HivePartitionComponent(value, value), HivePartitioning::Escape(value) + "=" + component);
		compared += 4;
	}
	for (idx_t i = 0; i < 65536; i++) {
		string encoded {'%', static_cast<char>(i >> 8), static_cast<char>(i & 0xFF)};
		for (auto &text : {encoded, encoded + "x", "%C3" + encoded, encoded + "%A4"}) {
			CHECK_EQUAL(Outcome([&] { return HivePartitionUnescape(text); }),
			            Outcome([&] { return HivePartitioning::Unescape(text); }));
			compared++;
		}
	}
	auto codecs = Combinations("gzAUtoNe_", 4);
	vector<string> named {"gzip", "GZIP",        "zstd",         "ZsTd",   "none",  "NONE", "infer",
	                      "Auto", "auto_detect", "uncompressed", "snappy", "bzip2", "lz4",  " gzip"};
	codecs.insert(codecs.end(), named.begin(), named.end());
	for (auto &codec : codecs) {
		auto expected = string("[]");
		if (!codec.empty()) {
			FileCompressionType compression(codec);
			expected = "[" + string(compression.IsCompressed() ? compression.ToString() : "") + "]";
			if (compression.IsCompressed() && compression != FileCompressionType::GZIP &&
			    compression != FileCompressionType::ZSTD) {
				expected = "THROW Not implemented: Can not write to Hive table 'db.t': it records " +
				           compression.ToString() +
				           " compression, DuckDB writes only gzip and zstd compressed csv and json files";
			}
		}
		CHECK_EQUAL(TextCodec(codec), expected);
		compared++;
	}
	auto types = TypeCorpus();
	vector<optional_ptr<const LogicalType>> logical_types;
	vector<LogicalType> converted;
	converted.reserve(types.size());
	for (auto &type : types) {
		try {
			converted.push_back(HiveTypes::ToLogicalType(type));
			logical_types.push_back(converted.back());
		} catch (std::exception &) {
			logical_types.push_back(nullptr);
		}
	}
	for (idx_t a = 0; a < types.size(); a++) {
		for (idx_t b = 0; b < types.size(); b++) {
			if (!logical_types[a] || !logical_types[b]) {
				continue;
			}
			auto same = *logical_types[a] == *logical_types[b];
			if (HiveType::SameColumnType(types[a], types[b]) != same) {
				fprintf(stderr, "SameColumnType('%s', '%s') disagrees with LogicalType equality\n",
				        Printable(types[a]).c_str(), Printable(types[b]).c_str());
				failures++;
			}
			compared++;
		}
	}
	CHECK_EQUAL(HiveTypes::ToLogicalType("struct<a:array<decimal(4,2)>,b:map<string,timestamp>>").ToString(),
	            "STRUCT(a DECIMAL(4,2)[], b MAP(VARCHAR, TIMESTAMP))");
	CHECK_EQUAL(HiveTypes::ToLogicalType("struct<``:int>").ToString(), "TUPLE(INTEGER)");
	CHECK(HiveTypes::ToLogicalType("variant") == LogicalType::VARIANT());
	CHECK(HiveTypes::ToLogicalType("timestamptz") == LogicalType::TIMESTAMP_TZ);
	printf("compared %llu results with DuckDB's\n", static_cast<unsigned long long>(compared));
}
#endif

//! The script diffs this between the standalone and the DuckDB build
void DumpParity() {
	for (auto &value : IntegerCorpus()) {
		printf("integer %s => %s\n", Printable(value).c_str(), Printable(ParsedInteger(value)).c_str());
	}
	for (auto &value : UTF8Corpus()) {
		printf("utf8 %s => %s %s\n", Printable(value).c_str(), UTF8Outcome(value).c_str(),
		       Printable(FirstCharacter(value)).c_str());
	}
	for (auto &type : TypeCorpus()) {
		printf("type %s => %s\n", Printable(type).c_str(), Printable(ParsedType(type)).c_str());
	}
	for (auto &value : PartitionValueCorpus()) {
		printf("partition %s => %s %s %s\n", Printable(value).c_str(),
		       Printable(HivePartitionEscapeValue(value)).c_str(),
		       Printable(HivePartitionComponent(value, value)).c_str(),
		       Printable(Outcome([&] { return HivePartitionUnescape(value); })).c_str());
	}
}

} // namespace

int main(int argc, char **argv) {
	if (argc > 1 && strcmp(argv[1], "--dump") == 0) {
		DumpParity();
		return 0;
	}
	TestHelpers();
	TestLocation();
	TestTableInfo();
	TestTypes();
	TestStatistics();
	TestTimestampFormats();
#ifndef HIVE_STANDALONE
	TestAgainstDuckDB();
#endif
	if (failures > 0) {
		fprintf(stderr, "%llu check(s) failed\n", static_cast<unsigned long long>(failures));
		return 1;
	}
	printf("hive/core: all checks passed\n");
	return 0;
}
