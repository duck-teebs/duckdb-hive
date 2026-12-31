#include "hive/util/hive_exception.hpp"

#include <new>

namespace duckdb_hive {

namespace {

struct ExceptionEntry {
	ExceptionType type;
	const char *text;
};

constexpr ExceptionEntry EXCEPTION_MAP[] = {{ExceptionType::INVALID, "Invalid"},
                                            {ExceptionType::OUT_OF_RANGE, "Out of Range"},
                                            {ExceptionType::CONVERSION, "Conversion"},
                                            {ExceptionType::UNKNOWN_TYPE, "Unknown Type"},
                                            {ExceptionType::DECIMAL, "Decimal"},
                                            {ExceptionType::MISMATCH_TYPE, "Mismatch Type"},
                                            {ExceptionType::DIVIDE_BY_ZERO, "Divide by Zero"},
                                            {ExceptionType::OBJECT_SIZE, "Object Size"},
                                            {ExceptionType::INVALID_TYPE, "Invalid type"},
                                            {ExceptionType::SERIALIZATION, "Serialization"},
                                            {ExceptionType::TRANSACTION, "TransactionContext"},
                                            {ExceptionType::NOT_IMPLEMENTED, "Not implemented"},
                                            {ExceptionType::EXPRESSION, "Expression"},
                                            {ExceptionType::CATALOG, "Catalog"},
                                            {ExceptionType::PARSER, "Parser"},
                                            {ExceptionType::BINDER, "Binder"},
                                            {ExceptionType::PLANNER, "Planner"},
                                            {ExceptionType::SCHEDULER, "Scheduler"},
                                            {ExceptionType::EXECUTOR, "Executor"},
                                            {ExceptionType::CONSTRAINT, "Constraint"},
                                            {ExceptionType::INDEX, "Index"},
                                            {ExceptionType::STAT, "Stat"},
                                            {ExceptionType::CONNECTION, "Connection"},
                                            {ExceptionType::SYNTAX, "Syntax"},
                                            {ExceptionType::SETTINGS, "Settings"},
                                            {ExceptionType::OPTIMIZER, "Optimizer"},
                                            {ExceptionType::NULL_POINTER, "NullPointer"},
                                            {ExceptionType::IO, "IO"},
                                            {ExceptionType::INTERRUPT, "INTERRUPT"},
                                            {ExceptionType::FATAL, "FATAL"},
                                            {ExceptionType::INTERNAL, "INTERNAL"},
                                            {ExceptionType::INVALID_INPUT, "Invalid Input"},
                                            {ExceptionType::OUT_OF_MEMORY, "Out of Memory"},
                                            {ExceptionType::PERMISSION, "Permission"},
                                            {ExceptionType::PARAMETER_NOT_RESOLVED, "Parameter Not Resolved"},
                                            {ExceptionType::PARAMETER_NOT_ALLOWED, "Parameter Not Allowed"},
                                            {ExceptionType::DEPENDENCY, "Dependency"},
                                            {ExceptionType::MISSING_EXTENSION, "Missing Extension"},
                                            {ExceptionType::HTTP, "HTTP"},
                                            {ExceptionType::AUTOLOAD, "Extension Autoloading"},
                                            {ExceptionType::SEQUENCE, "Sequence"},
                                            {ExceptionType::INVALID_CONFIGURATION, "Invalid Configuration"},
                                            {ExceptionType::DATA_CORRUPTION, "Data Corruption"},
                                            {ExceptionType::RESOURCE_IN_USE, "Resource In Use"}};

string SanitizeErrorMessage(string error) {
	return StringUtil::Replace(std::move(error), string("\0", 1), "\\0");
}

string ConstructFinalMessage(ExceptionType type, const string &raw_message) {
	string error;
	if (type != ExceptionType::UNKNOWN_TYPE) {
		error = Exception::ExceptionTypeToString(type) + " ";
	}
	error += "Error: " + raw_message;
	if (type == ExceptionType::INTERNAL) {
		error += "\nThis error signals an assertion failure within DuckDB. This usually occurs due to "
		         "unexpected conditions or errors in the program's logic.\nFor more information, see "
		         "https://duckdb.org/docs/current/dev/internal_errors";
	}
	return error;
}

} // namespace

void ThrowInternalError(const char *message) {
	throw InternalException(message);
}

Exception::Exception(ExceptionType exception_type, const string &message)
    : std::runtime_error(ToJSON(exception_type, message)) {
}

Exception::Exception(const unordered_map<string, string> &extra_info, ExceptionType exception_type,
                     const string &message)
    : std::runtime_error(ToJSON(extra_info, exception_type, message)) {
}

string Exception::ToJSON(ExceptionType type, const string &message) {
	return ToJSON(unordered_map<string, string>(), type, message);
}

string Exception::ToJSON(const unordered_map<string, string> &extra_info, ExceptionType type, const string &message) {
	vector<pair<string, string>> entries {{"exception_type", ExceptionTypeToString(type)},
	                                      {"exception_message", message}};
	entries.insert(entries.end(), extra_info.begin(), extra_info.end());
	return HiveWriteJSONObject(entries);
}

ExceptionType Exception::StringToExceptionType(const string &type) {
	for (auto &entry : EXCEPTION_MAP) {
		if (entry.text == type) {
			return entry.type;
		}
	}
	return ExceptionType::INVALID;
}

string Exception::ExceptionTypeToString(ExceptionType type) {
	for (auto &entry : EXCEPTION_MAP) {
		if (entry.type == type) {
			return entry.text;
		}
	}
	return "Unknown";
}

ErrorData::ErrorData() : initialized(false), type(ExceptionType::INVALID) {
}

ErrorData::ErrorData(const std::exception &ex) : ErrorData(string(ex.what())) {
}

ErrorData::ErrorData(ExceptionType type_p, const string &message)
    : initialized(true), type(type_p), raw_message(SanitizeErrorMessage(message)),
      final_message(ConstructFinalMessage(type, raw_message)) {
}

//! A message in the JSON form of DuckDB's exceptions gives their type and message, as in DuckDB
ErrorData::ErrorData(const string &message) : initialized(true), type(ExceptionType::INVALID) {
	if (message.empty() || message[0] != '{') {
		if (message == std::bad_alloc().what()) {
			type = ExceptionType::OUT_OF_MEMORY;
			raw_message = "Allocation failure";
		} else {
			raw_message = message;
		}
		final_message = ConstructFinalMessage(type, raw_message);
		return;
	}
	for (auto &entry : StringUtil::ParseJSONMap(message)) {
		if (entry.first == "exception_type") {
			type = Exception::StringToExceptionType(entry.second);
		} else if (entry.first == "exception_message") {
			raw_message = SanitizeErrorMessage(entry.second);
		} else {
			extra_info[entry.first] = entry.second;
		}
	}
	final_message = ConstructFinalMessage(type, raw_message);
}

void ErrorData::Throw(const string &prepended_message) const {
	throw Exception(extra_info, type, prepended_message + raw_message);
}

} // namespace duckdb_hive
