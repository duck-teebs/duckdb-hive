// Run standalone and against libduckdb by scripts/check_pure_layers.sh; against libduckdb the core's own
// implementations of DuckDB behavior are also compared with DuckDB's

#include "hive/core/helpers.hpp"
#include "hive/core/hive_location.hpp"
#include "hive/core/hive_statistics.hpp"
#include "hive/core/hive_timestamp_formats.hpp"
#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

#ifndef HIVE_STANDALONE
#include "duckdb/common/hive_partitioning.hpp"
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
