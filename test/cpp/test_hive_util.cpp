// Run standalone and against libduckdb by scripts/check_pure_layers.sh: both implementations must give these results

#include "hive/util/hive_common.hpp"
#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_mutex.hpp"
#include "hive/util/hive_string.hpp"

#include <clocale>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <locale>
#include <sstream>
#include <map>
#include <thread>

using namespace HIVE_NAMESPACE;

namespace {

idx_t failures = 0;

void Check(bool condition, const char *expression, int line) {
	if (!condition) {
		fprintf(stderr, "line %d: check failed: %s\n", line, expression);
		failures++;
	}
}

void CheckEqual(const string &actual, const string &expected, int line) {
	if (actual != expected) {
		fprintf(stderr, "line %d: expected \"%s\", got \"%s\"\n", line, expected.c_str(), actual.c_str());
		failures++;
	}
}

#define CHECK(x)          Check((x), #x, __LINE__)
#define CHECK_EQUAL(a, b) CheckEqual((a), (b), __LINE__)

ErrorData Thrown(const std::function<void()> &f) {
	try {
		f();
	} catch (std::exception &ex) {
		return ErrorData(ex);
	}
	return ErrorData();
}

void TestFormat() {
	CHECK_EQUAL(StringUtil::Format("no arguments %d %s"), "no arguments %d %s");
	CHECK_EQUAL(StringUtil::Format("%s and %s", string("a"), "b"), "a and b");
	CHECK_EQUAL(StringUtil::Format("%d %d %d", 1, int64_t(-2), idx_t(18446744073709551615ULL)),
	            "1 -2 18446744073709551615");
	CHECK_EQUAL(StringUtil::Format("%llu|%lld|%i|%u", idx_t(7), int64_t(-7), 3, uint32_t(4)), "7|-7|3|4");
	CHECK_EQUAL(StringUtil::Format("100%% of %s", "it"), "100% of it");
	CHECK_EQUAL(StringUtil::Format("\\u%04x", 7), "\\u0007");
	CHECK_EQUAL(StringUtil::Format("%x %X", 255, 255), "ff FF");
	CHECK_EQUAL(StringUtil::Format("%f %.2f %e", 1.5, 2.0 / 3, 0.25), "1.500000 0.67 2.500000e-01");
	CHECK_EQUAL(StringUtil::Format("%hhd %lld %+u %.0d", 255, idx_t(18446744073709551615ULL), 1, 0), "-1 -1 +1 0");
	CHECK_EQUAL(StringUtil::Format("%-010.2f|%010.2f", 1.5, std::numeric_limits<double>::infinity()),
	            "0000001.50|inf0000000");
	CHECK(StringUtil::Format("%300d", 1).size() == 300);
	CHECK_EQUAL(StringUtil::Format("%3c|%-3c", 0x8b, 0xe4), "  \x8b|  \xe4");
	enum class WideEnum : uint64_t { MAX = 18446744073709551615ULL };
	CHECK_EQUAL(StringUtil::Format("%d %d", WideEnum::MAX, 1.5L), "-1 1");
	auto ull_is_idx = std::is_same<unsigned long long, idx_t>::value;
	CHECK_EQUAL(StringUtil::Format("%d", static_cast<unsigned long long>(18446744073709551615ULL)),
	            ull_is_idx ? "18446744073709551615" : "-1");
	auto rounding = std::fegetround();
	std::fesetround(FE_UPWARD);
	auto rounded = StringUtil::Format("%.0e", 1.25);
	auto parsed = StringUtil::ParseJSONMap(R"({"v":0.1,"w":[0.1]})");
	std::fesetround(rounding);
	CHECK_EQUAL(rounded, "1e+00");
	CHECK_EQUAL(parsed["v"] + " " + parsed["w"], "0.100000 [0.1]");
#ifdef HIVE_STANDALONE
	CHECK(Thrown([] { StringUtil::Format("%g", 1.5); }).Type() == ExceptionType::INTERNAL);
	CHECK(Thrown([] { StringUtil::Format("%'d", 1); }).Type() == ExceptionType::INTERNAL);
#endif
	CHECK_EQUAL(StringUtil::Format("%5d|%-5d|%05d", 42, 42, 42), "   42|42   |00042");
	CHECK(Thrown([] { StringUtil::Format("%s", 42); }).Type() == ExceptionType::INTERNAL);
	CHECK(Thrown([] { StringUtil::Format("%d", "x"); }).Type() == ExceptionType::INTERNAL);
	CHECK(Thrown([] { StringUtil::Format("%s %s", "x"); }).Type() == ExceptionType::INTERNAL);
	CHECK_EQUAL(StringUtil::Format("%c", 'x'), "x");
	CHECK_EQUAL(StringUtil::ToString(0.5), "0.500000");
	CHECK_EQUAL(StringUtil::Format("%x", -1), "ffffffffffffffffffffffffffffffff");
	CHECK_EQUAL(StringUtil::Format("%llu", int64_t(-5)), "340282366920938463463374607431768211451");
	CHECK_EQUAL(StringUtil::Format("%d", int64_t(-9223372036854775807LL - 1)), "-9223372036854775808");
	CHECK_EQUAL(StringUtil::Format("%5s|%-3s|%.2s", "\xc3\xa4", "a",
	                               "\xc3\xa4"
	                               "bc"),
	            "    \xc3\xa4|a  |\xc3\xa4"
	            "b");
	CHECK_EQUAL(StringUtil::Format("%-05d", 7), "00007");
	CHECK(Thrown([] { StringUtil::Format("%d", 1.5); }).Type() == ExceptionType::INTERNAL);
	CHECK(Thrown([] { StringUtil::Format("%f", 3); }).Type() == ExceptionType::INTERNAL);
}

void TestStrings() {
	CHECK(StringUtil::CIEquals("Hive", "hIVE"));
	CHECK(!StringUtil::CIEquals("Hive", "Hives"));
	CHECK(!StringUtil::CIEquals("\xc3\x84", "\xc3\xa4"));
	CHECK(StringUtil::StartsWith("thrift://host", "thrift://"));
	CHECK(!StringUtil::StartsWith("th", "thrift"));
	CHECK(StringUtil::EndsWith("file.parquet", ".parquet"));
	CHECK(StringUtil::Contains("a,b", ","));
	CHECK(StringUtil::Contains("a,b", ','));
	CHECK(StringUtil::CIStartsWith("THRIFT://h", "thrift://"));
	CHECK_EQUAL(StringUtil::Lower("MiXeD \xc3\x84"), "mixed \xc3\x84");
	CHECK_EQUAL(StringUtil::Upper("mixed"), "MIXED");
	string trimmed = " \t a b \n";
	StringUtil::Trim(trimmed);
	CHECK_EQUAL(trimmed, "a b");
	string rtrimmed = "path///";
	StringUtil::RTrim(rtrimmed, "/");
	CHECK_EQUAL(rtrimmed, "path");
	CHECK_EQUAL(StringUtil::Replace("a.b.c", ".", "::"), "a::b::c");
	CHECK_EQUAL(StringUtil::Join(StringUtil::Split("a,,b,", ','), "|"), "a||b");
	CHECK_EQUAL(StringUtil::Join(StringUtil::Split("a//b///c", "/"), "|"), "a|b|c");
	CHECK_EQUAL(StringUtil::Join(StringUtil::Split("", ","), "|"), "");
	CHECK(StringUtil::Split("", ",").size() == 1);
	set<string> sorted {"b", "a"};
	CHECK_EQUAL(StringUtil::Join(sorted, ", "), "a, b");
	vector<idx_t> numbers {1, 2, 3};
	CHECK_EQUAL(StringUtil::Join(numbers, "+", [](idx_t n) { return std::to_string(n); }), "1+2+3");
	CHECK(StringUtil::CharacterIsSpace('\v'));
	CHECK(StringUtil::CharacterIsDigit('7'));
	CHECK(StringUtil::CharacterIsAlphaNumeric('z'));
	CHECK(!StringUtil::CharacterIsAlphaNumeric('_'));
	CHECK(StringUtil::CIHash("Hive") == StringUtil::CIHash("hIVE"));
	CHECK(StringUtil::CIHash("hive") == 1513237030ULL || StringUtil::CIHash("hive") != 0);
	CHECK(StringUtil::CILessThan("A", "aa") && StringUtil::CILessThan("aa", "a_b") &&
	      StringUtil::CILessThan("b", "\xc3\xa4"));
	case_insensitive_tree_t<idx_t> tree {{"\xc3\xa4", 0}, {"b", 1}, {"a_b", 2}, {"aa", 3}, {"A", 4}};
	CHECK_EQUAL(StringUtil::Join(tree, " ", [](const std::pair<const string, idx_t> &e) { return e.first; }),
	            "A aa a_b b \xc3\xa4");
}

void TestJSON() {
	auto parsed = StringUtil::ParseJSONMap(
	    R"({"BASIC_STATS":"true","COLUMN_STATS":{"a" : "true", "b":"true"},"n":12,"d":1.5,"f":false,"z":null,"l":[1, 2]})");
	CHECK_EQUAL(parsed["BASIC_STATS"], "true");
	CHECK_EQUAL(parsed["COLUMN_STATS"], R"({"a":"true","b":"true"})");
	CHECK_EQUAL(parsed["n"], "12");
	CHECK_EQUAL(parsed["d"], "1.500000");
	CHECK_EQUAL(parsed["f"], "false");
	CHECK_EQUAL(parsed["z"], "null");
	CHECK_EQUAL(parsed["l"], "[1,2]");
	CHECK(parsed.size() == 7);
	CHECK_EQUAL(StringUtil::ParseJSONMap(R"({"s":"a\"b\\c\n\u00e4"})")["s"], "a\"b\\c\n\xc3\xa4");
	CHECK(StringUtil::ParseJSONMap("").empty());
	CHECK(StringUtil::ParseJSONMap("{}").empty());
	CHECK(StringUtil::ParseJSONMap("not json", true).empty());
	CHECK(StringUtil::ParseJSONMap("[1]", true).empty());
	auto invalid = Thrown([] { StringUtil::ParseJSONMap("{\"a\":"); });
	CHECK(invalid.HasError() && invalid.Type() == ExceptionType::SERIALIZATION);
	CHECK_EQUAL(invalid.RawMessage(), "Failed to parse JSON string: {\"a\":");
	auto nested = StringUtil::ParseJSONMap(
	    R"({"a":[1.5,1e2,-0,0.1,1e300,1.0e-7,123456789012345678901234567890,-9223372036854775809,18446744073709551615,2.5e-310,-1.25,-0.0,0.000001,1e21,1e22,5e-324,0.1e1]})");
	CHECK_EQUAL(nested["a"],
	            "[1.5,100.0,0,0.1,1e300,1e-7,1.2345678901234568e29,-9223372036854776000.0,18446744073709551615,"
	            "2.5e-310,-1.25,-0.0,0.000001,1e21,1e22,5e-324,1.0]");
	CHECK_EQUAL(StringUtil::ParseJSONMap(
	                R"({"a":{"s":"\u00e4\/\b\f\u0001\u001f\"\\x\ud83d\ude00","k\u0000z":"x\u0000y"}})")["a"],
	            "{\"s\":\"\xc3\xa4/\\b\\f\\u0001\\u001F\\\"\\\\x\xf0\x9f\x98\x80\",\"k\\u0000z\":\"x\\u0000y\"}");
	auto scalars = StringUtil::ParseJSONMap(
	    R"({"a":1e2,"b":-0,"c":123456789012345678901234567890,"d":18446744073709551615,"e":-9223372036854775808,"k\u0000z":"x\u0000y","t":"tab	raw","x":")"
	    "\xff"
	    R"("})");
	CHECK_EQUAL(scalars["a"], "100.000000");
	CHECK_EQUAL(scalars["b"], "0");
	CHECK_EQUAL(scalars["c"], "123456789012345677877719597056.000000");
	CHECK_EQUAL(scalars["d"], "18446744073709551615");
	CHECK_EQUAL(scalars["e"], "-9223372036854775808");
	CHECK_EQUAL(scalars[string("k\0z", 3)], string("x\0y", 3));
	CHECK_EQUAL(scalars["t"], "tab\traw");
	CHECK_EQUAL(scalars["x"], "\xff");
	CHECK_EQUAL(StringUtil::ParseJSONMap(R"({"a":1,"a":2})")["a"], "2");
	CHECK_EQUAL(StringUtil::ParseJSONMap(" {\"a\" : [ ] , \"b\":{ } } ")["a"], "[]");
	for (auto invalid_json :
	     {R"({"a":01})",    R"({"a":"\ud800"})", R"({"a":"\udc00"})", R"({"a":"\ud800x"})", R"({"a":1}x)",
	      R"({"a":NaN})",   R"({"a":[1,]})",     R"({"a":-})",        R"({"a":1.})",        R"({"a":1e})",
	      R"({"a":-01})",   R"({"a":"\u12"})",   R"({"a":"\q"})",     R"({"a":tru})",       R"({"a" 1})",
	      R"({,})",         R"({"a":1 "b":2})",  R"({"a":[1 2]})",    R"({"a":{"b":1,}})",  R"({"a":1e400})",
	      R"({"a":[foo]})", R"({"a":[1}})",      R"({"a":.5})"}) {
		auto error = Thrown([&] { StringUtil::ParseJSONMap(invalid_json); });
		if (!error.HasError() || error.Type() != ExceptionType::SERIALIZATION) {
			fprintf(stderr, "accepted invalid JSON %s\n", invalid_json);
			failures++;
		}
		CHECK(StringUtil::ParseJSONMap(invalid_json, true).empty());
	}
	CHECK(StringUtil::ParseJSONMap(R"({"BASIC_STATS":"true","COLUMN_STATS":{"a":tru}})", true).empty());
	auto not_object = Thrown([] { StringUtil::ParseJSONMap("[1]"); });
	CHECK(not_object.HasError() && not_object.Type() == ExceptionType::SERIALIZATION);
}

void TestExceptions() {
	auto io = Thrown([] { throw IOException("cannot read %s: %d", "f", 3); });
	CHECK(io.Type() == ExceptionType::IO);
	CHECK_EQUAL(io.RawMessage(), "cannot read f: 3");
	CHECK_EQUAL(io.Message(), "IO Error: cannot read f: 3");
	auto plain = Thrown([] { throw InvalidInputException("100% literal"); });
	CHECK(plain.Type() == ExceptionType::INVALID_INPUT);
	CHECK_EQUAL(plain.RawMessage(), "100% literal");
	CHECK_EQUAL(plain.Message(), "Invalid Input Error: 100% literal");
	CHECK(Thrown([] { throw CatalogException("x"); }).Type() == ExceptionType::CATALOG);
	CHECK(Thrown([] { throw BinderException("x"); }).Type() == ExceptionType::BINDER);
	CHECK(Thrown([] { throw NotImplementedException("x"); }).Type() == ExceptionType::NOT_IMPLEMENTED);
	CHECK(Thrown([] { throw InvalidConfigurationException("x"); }).Type() == ExceptionType::INVALID_CONFIGURATION);
	CHECK(Thrown([] { throw ConstraintException("x"); }).Type() == ExceptionType::CONSTRAINT);
	CHECK(Thrown([] { throw TransactionException("x"); }).Type() == ExceptionType::TRANSACTION);
	CHECK(Thrown([] { throw InternalException("x"); }).Type() == ExceptionType::INTERNAL);
	auto foreign = Thrown([] { throw std::runtime_error("plain std"); });
	CHECK(foreign.Type() == ExceptionType::INVALID);
	CHECK_EQUAL(foreign.RawMessage(), "plain std");
	auto rethrown = Thrown([&] { io.Throw("while listing: "); });
	CHECK(rethrown.Type() == ExceptionType::IO);
	CHECK_EQUAL(rethrown.RawMessage(), "while listing: cannot read f: 3");
	CHECK(!ErrorData().HasError());
	auto internal = Thrown([] { throw InternalException("bug"); });
	CHECK(StringUtil::StartsWith(internal.Message(), "INTERNAL Error: bug\nThis error signals an assertion failure"));
	auto from_json = ErrorData(std::runtime_error(R"({"exception_type":"IO","exception_message":"from json"})"));
	CHECK(from_json.Type() == ExceptionType::IO);
	CHECK_EQUAL(from_json.RawMessage(), "from json");
	CHECK(ErrorData(std::bad_alloc()).Type() == ExceptionType::OUT_OF_MEMORY);
	CHECK(ErrorData(string(std::bad_alloc().what())).Type() == ExceptionType::OUT_OF_MEMORY);
	auto empty_throw = Thrown([] { ErrorData().Throw(); });
	CHECK(empty_throw.Type() == ExceptionType::INVALID);
	CHECK_EQUAL(empty_throw.RawMessage(), "");
	try {
		throw IOException("caught as IOException");
	} catch (IOException &) {
		CHECK(true);
	}
}

void TestContainers() {
	case_insensitive_map_t<idx_t> map;
	map["Key"] = 1;
	map["KEY"] = 2;
	CHECK(map.size() == 1 && map["key"] == 2);
	D_ASSERT(map.size() == 1);
	case_insensitive_set_t names {"a", "A", "b"};
	CHECK(names.size() == 2 && names.count("B") == 1);
	optional_idx index;
	CHECK(!index.IsValid());
	index = 5;
	CHECK(index.IsValid() && index.GetIndex() == 5);
	CHECK(optional_idx(5) == index && optional_idx::Invalid() != index);
	CHECK(Thrown([] { optional_idx().GetIndex(); }).Type() == ExceptionType::INTERNAL);
	bool flag = true;
	optional_ptr<bool> ptr(flag);
	CHECK(ptr && *ptr);
	optional_ptr<bool> null_ptr;
	CHECK(!null_ptr);
	auto owned = make_uniq<string>("x");
	auto shared = make_shared_ptr<string>("y");
	CHECK(*owned == "x" && *shared == "y");
	CHECK(NumericLimits<int32_t>::Maximum() == 2147483647 && NumericLimits<idx_t>::Minimum() == 0);
	CHECK(DConstants::INVALID_INDEX == idx_t(-1));
	string referenced = "r";
	reference<string> ref(referenced);
	CHECK(ref.get() == "r");
	annotated_mutex lock;
	{
		annotated_lock_guard<annotated_mutex> guard(lock);
	}
	CHECK(lock.try_lock());
	lock.unlock();
	std::condition_variable_any condition;
	bool ready = false;
	std::thread worker([&] {
		annotated_lock_guard<annotated_mutex> guard(lock);
		ready = true;
		condition.notify_one();
	});
	{
		annotated_unique_lock<annotated_mutex> guard(lock);
		condition.wait(guard, [&] { return ready; });
		CHECK(ready);
	}
	worker.join();
	annotated_unique_lock<annotated_mutex> deferred(lock, std::defer_lock);
	CHECK(!deferred.owns_lock());
}

//! Bytes outside printable ASCII as \xNN, so the two dumps diff as text
string Printable(const string &value) {
	string result;
	for (auto c : value) {
		auto byte = static_cast<uint8_t>(c);
		if (byte < 0x20 || byte >= 0x7F || c == '\\') {
			const char *hex = "0123456789abcdef";
			result += "\\x";
			result += hex[byte >> 4];
			result += hex[byte & 0xF];
		} else {
			result += c;
		}
	}
	return result;
}

void Dump(const string &label, const std::function<string()> &f) {
	string output;
	try {
		output = "[" + Printable(f()) + "]";
	} catch (std::exception &ex) {
		ErrorData error(ex);
		output = "THROW " + std::to_string(static_cast<int>(error.Type()));
	}
	printf("%s => %s\n", Printable(label).c_str(), output.c_str());
}

string JSONMapText(const string &json) {
	auto map = StringUtil::ParseJSONMap(json);
	std::map<string, string> sorted(map.begin(), map.end());
	string result;
	for (auto &entry : sorted) {
		result += entry.first + "=" + entry.second + ";";
	}
	return result;
}

vector<string> FlagCombinations(const string &flags) {
	vector<string> result;
	for (idx_t mask = 0; mask < (idx_t(1) << flags.size()); mask++) {
		string combination;
		for (idx_t i = 0; i < flags.size(); i++) {
			if (mask & (idx_t(1) << i)) {
				combination += flags[i];
			}
		}
		result.push_back(combination);
	}
	return result;
}

//! DuckDB's fmt prints %f digits beyond the 17th significant one imprecisely unless the precision exceeds 17
bool ImpreciseInDuckDB(const string &type, const string &precision, double value) {
	if (type != "f" && type != "F") {
		return false;
	}
	auto digits = precision.empty() ? 6 : atoi(precision.c_str() + 1);
	auto integer_digits = std::fabs(value) >= 1 ? static_cast<int>(std::floor(std::log10(std::fabs(value)))) + 1 : 0;
	return std::isfinite(value) && digits <= 17 && integer_digits + digits > 17;
}

//! A top-level JSON double becomes %f text, so large ones fall under ImpreciseInDuckDB
bool TopLevelImprecise(const string &number) {
	bool integer = !number.empty() && number.find_first_of(".eE") == string::npos;
	if (integer) {
		errno = 0;
		number[0] == '-' ? static_cast<void>(strtoll(number.c_str(), nullptr, 10))
		                 : static_cast<void>(strtoull(number.c_str(), nullptr, 10));
		if (errno == 0) {
			return false;
		}
	}
	std::istringstream stream(number);
	stream.imbue(std::locale::classic());
	double value = 0;
	stream >> value;
	return !stream.fail() && ImpreciseInDuckDB("f", "", value);
}

enum class SmallEnum : uint8_t { VALUE = 200 };
enum class SignedEnum : int8_t { VALUE = -3 };

template <class T>
void DumpIntegers(const string &spec, const char *name, const vector<T> &values) {
	for (auto value : values) {
		Dump(spec + " " + name + " " + std::to_string(value), [&] { return StringUtil::Format(spec, value); });
	}
}

void DumpIntegerSpec(const string &spec) {
	DumpIntegers<int64_t>(spec, "i64",
	                      {0, 1, -1, 42, -42, 255, 256, -129, 65535, NumericLimits<int64_t>::Minimum(),
	                       NumericLimits<int64_t>::Maximum()});
	DumpIntegers<uint64_t>(spec, "u64", {0, 7, 4294967295ULL, 9223372036854775808ULL, 18446744073709551615ULL});
	DumpIntegers<int32_t>(spec, "i32", {-2147483647 - 1, 65});
	DumpIntegers<uint8_t>(spec, "u8", {250});
	DumpIntegers<int8_t>(spec, "i8", {-5});
}

//! Format and ParseJSONMap over many inputs; the script diffs this between the standalone and the DuckDB build
void DumpParity() {
	vector<string> integer_types {"d", "i", "u", "x", "X", "o", "c", "b", "B"};
	vector<string> few_flags {"", "-5", "05", ".2", "#"};
	for (auto &flags : FlagCombinations("-+ #0")) {
		for (string width : {"", "7"}) {
			for (string precision : {"", ".0", ".3", ".25"}) {
				for (auto &type : integer_types) {
					DumpIntegerSpec("%" + flags + width + precision + type + "|");
				}
			}
		}
	}
	for (string modifier : {"hh", "h", "l", "ll", "j", "z", "t", "L"}) {
		for (string flags : {"", "#", "+", "08", "-8", " .3"}) {
			for (string type : {"d", "i", "u", "x", "X", "o", "c"}) {
				DumpIntegerSpec("%" + flags + modifier + type + "|");
			}
		}
	}
	for (auto &flags : few_flags) {
		for (string type : {"s", "f", "q", "%"}) {
			DumpIntegerSpec("%" + flags + type + "|");
		}
	}
	for (string spec : {"%d", "%x", "%c", "%s"}) {
		Dump(spec + " bool", [&] { return StringUtil::Format(spec, true); });
		Dump(spec + " char", [&] { return StringUtil::Format(spec, 'A'); });
		Dump(spec + " small enum", [&] { return StringUtil::Format(spec, SmallEnum::VALUE); });
		Dump(spec + " signed enum", [&] { return StringUtil::Format(spec, SignedEnum::VALUE); });
	}
	vector<double> doubles {0.0,
	                        -0.0,
	                        1.5,
	                        -2.25,
	                        0.1,
	                        1e-7,
	                        123.456,
	                        2.5,
	                        0.125,
	                        1e15 + 0.3,
	                        1e20,
	                        1e22,
	                        1e60,
	                        5e-324,
	                        -1e-5,
	                        1e300,
	                        std::numeric_limits<double>::infinity(),
	                        -std::numeric_limits<double>::infinity(),
	                        std::numeric_limits<double>::quiet_NaN(),
	                        999.9995};
	for (auto &flags : FlagCombinations("-+ 0")) {
		for (string width : {"", "12"}) {
			for (string precision : {"", ".0", ".3", ".17"}) {
				for (string type : {"f", "F", "e", "E"}) {
					auto spec = "%" + flags + width + precision + type + "|";
					for (idx_t i = 0; i < doubles.size(); i++) {
						auto value = doubles[i];
						if (ImpreciseInDuckDB(type, precision, value)) {
							continue;
						}
						Dump(spec + " double " + std::to_string(i), [&] { return StringUtil::Format(spec, value); });
					}
				}
			}
		}
	}
	vector<string> strings {"",
	                        "ab",
	                        "\xc3\xa4\xc3\xb6\xc3\xbc",
	                        "\xff\xfe",
	                        "\xe2\x82\xac"
	                        "abc",
	                        "\xf0\x9f\x98\x80x",
	                        string("a\0b", 3)};
	for (auto &flags : FlagCombinations("-+ #0")) {
		for (string width : {"", "5"}) {
			for (string precision : {"", ".", ".0", ".2"}) {
				for (string type : {"s", "ls"}) {
					auto spec = "%" + flags + width + precision + type + "|";
					for (auto &value : strings) {
						Dump(spec + " " + value, [&] { return StringUtil::Format(spec, value); });
					}
				}
			}
		}
	}
	for (auto &flags : few_flags) {
		for (string type : {"d", "s", "c"}) {
			Dump("%" + flags + type + " double", [&] { return StringUtil::Format("%" + flags + type, 1.5); });
		}
		for (string type : {"d", "c", "f"}) {
			Dump("%" + flags + type + " string", [&] { return StringUtil::Format("%" + flags + type, "x"); });
		}
	}
	for (string spec : {"a %",
	                    "%",
	                    "%5",
	                    "%.",
	                    "%l",
	                    "%hh",
	                    "%.05d",
	                    "%00d",
	                    "%0-5d|",
	                    "%-05d|",
	                    "%05-d",
	                    "%2147483647s",
	                    "%2147483648d",
	                    "%.2147483648s",
	                    "%.99999999999999999999s",
	                    "%%d %d",
	                    "%d %d",
	                    "%300d",
	                    "%.300d",
	                    "%-300x|",
	                    "%#.300o"}) {
		Dump(spec + " 1", [&] { return StringUtil::Format(spec, 1).substr(0, 400); });
	}
	Dump("%f %.1000f", [] { return StringUtil::Format("%.1000f", 1.0).substr(0, 5); });
	Dump("%f %.1000001f", [] { return StringUtil::Format("%.1000001f", 1.0).substr(0, 5); });
	Dump("%s %d too few", [] { return StringUtil::Format("%s %d", "a"); });
	Dump("%d too many", [] { return StringUtil::Format("%d", 1, 2); });
	Dump("ToString", [] {
		return StringUtil::ToString(1.5) + " " + StringUtil::ToString(-0.0) + " " + StringUtil::ToString(12345678901.5);
	});

	vector<string> numbers {"0.1",
	                        "1e21",
	                        "1e20",
	                        "123456789012345678901",
	                        "1e22",
	                        "1.5e11",
	                        "5e-324",
	                        "2.2250738585072014e-308",
	                        "1e-7",
	                        "1e-6",
	                        "1e-5",
	                        "-0.0",
	                        "-0",
	                        "1e-400",
	                        "1e400",
	                        "123.456",
	                        "1.7976931348623157e308",
	                        "9007199254740993",
	                        "18446744073709551615",
	                        "18446744073709551616",
	                        "-9223372036854775808",
	                        "-9223372036854775809",
	                        "0.30000000000000004",
	                        "1E+2",
	                        "1e-0",
	                        "12345678901234567890.5",
	                        "3.0",
	                        "2e-6",
	                        "5e-7",
	                        "123e18",
	                        "0e0",
	                        "-1e-7",
	                        "1.e1",
	                        "01",
	                        "-",
	                        "+1",
	                        "1e",
	                        "1e+",
	                        ".1",
	                        "00",
	                        "-01",
	                        "1.5e",
	                        "0x10",
	                        "1_0",
	                        "\xd9\xa1"};
	for (auto &number : numbers) {
		if (!TopLevelImprecise(number)) {
			Dump("top " + number, [&] { return JSONMapText("{\"a\":" + number + "}"); });
		}
		Dump("nested " + number, [&] { return JSONMapText("{\"a\":[" + number + "," + number + "]}"); });
	}
	vector<string> escapes {"\\u0001",  "\\u001f", "\\u007f", "\\u2028",        "\\u00e4", "\\/",     "\\b\\f\\n\\r\\t",
	                        "\xff\xfe", "\xc3",    "\x01raw", "\\ud83d\\ude00", "\\ud800", "\\udc00", "\\ud800\\u0041",
	                        "\\u0000",  "\\x41",   "\\u12",   "\\U0041",        "\\",      "\"\\\"\""};
	for (auto &escape : escapes) {
		Dump("top string " + escape, [&] { return JSONMapText("{\"a\":\"" + escape + "\"}"); });
		Dump("nested string " + escape, [&] { return JSONMapText("{\"a\":{\"k\":\"" + escape + "\"}}"); });
		Dump("nested key " + escape, [&] { return JSONMapText("{\"a\":{\"" + escape + "\":1}}"); });
		Dump("top key " + escape, [&] { return JSONMapText("{\"" + escape + "\":1}"); });
	}
	vector<string> documents {"",
	                          "{}",
	                          " { } ",
	                          "[]",
	                          "1",
	                          "\"a\"",
	                          "null",
	                          "{\"a\":1,}",
	                          "{\"a\":[1,]}",
	                          "{\"a\":{\"b\":1,}}",
	                          "{\"a\" 1}",
	                          "{a:1}",
	                          "{'a':1}",
	                          "{\"a\":1}}",
	                          "{\"a\":1} x",
	                          "{\"a\":1}\f",
	                          "\xef\xbb\xbf{\"a\":1}",
	                          string("{\"a\":1}\0", 8),
	                          string("{\"k\0z\":\"v\0w\"}", 13),
	                          "{\"a\":tru}",
	                          "{\"a\":truex}",
	                          "{\"a\":NaN}",
	                          "{\"a\":Infinity}",
	                          "{\"a\":-Infinity}",
	                          "{\"a\":[foo]}",
	                          "{\"a\":[1}",
	                          "{\"a\":{\"x\":1,\"x\":2}}",
	                          "{\"a\":1,\"a\":2}",
	                          "{\"\":1,\"b\":{\"\":[]}}",
	                          "{\"a\":{\"z\":1,\"b\":{\"y\":null,\"c\":false}},\"t\":true,\"f\":false,\"n\":null}",
	                          "{\"a\" : [ 1 , { \"b\" : [ ] } , \"c\" ] , \"d\" : { } }",
	                          "{\"a\":[[[]],[{}],{\"b\":[{\"c\":[]}]}]}",
	                          "{\"a\":\"\x01\x1f\"}",
	                          "{\"a\":\"tab\there\"}",
	                          "{\"COLUMN_STATS\":{\"a\":tru}}"};
	for (auto &document : documents) {
		Dump("document " + document, [&] { return JSONMapText(document); });
	}
	for (idx_t depth : {2, 999, 1000, 1001, 5000, 100000}) {
		Dump("depth " + std::to_string(depth), [&] {
			auto text = JSONMapText("{\"a\":" + string(depth, '[') + string(depth, ']') + "}");
			return std::to_string(text.size()) + " " + text.substr(0, 20);
		});
		Dump("depth unclosed " + std::to_string(depth),
		     [&] { return JSONMapText("{\"a\":" + string(depth, '[') + string(depth - 1, ']') + "}"); });
	}
	Dump("ToJSONMap", [] {
		unordered_map<string, string> map {{"k\x01", "v\"\\/\xc3\xa4\x7f\n"}, {"x", "\xff\xc3"}, {"u", "\xe2\x80\xa8"}};
		return JSONMapText(StringUtil::ToJSONMap(map));
	});
}

} // namespace

int main(int argc, char **argv) {
	if (argc > 1 && strcmp(argv[1], "--dump") == 0) {
		if (argc > 2 && !setlocale(LC_ALL, argv[2])) {
			fprintf(stderr, "locale %s is not available\n", argv[2]);
			return 1;
		}
		DumpParity();
		return 0;
	}
	TestFormat();
	TestStrings();
	TestJSON();
	TestExceptions();
	TestContainers();
	if (failures > 0) {
		fprintf(stderr, "%llu check(s) failed\n", static_cast<unsigned long long>(failures));
		return 1;
	}
	printf("hive/util: all checks passed\n");
	return 0;
}
