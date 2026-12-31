//===----------------------------------------------------------------------===//
//                         DuckDB
//
// hive/util/hive_exception.hpp
//
//===----------------------------------------------------------------------===//

#pragma once

#include "hive/util/hive_string.hpp"

#ifndef HIVE_STANDALONE

#include "duckdb/common/error_data.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/exception/binder_exception.hpp"
#include "duckdb/common/exception/catalog_exception.hpp"
#include "duckdb/common/exception/conversion_exception.hpp"
#include "duckdb/common/exception/transaction_exception.hpp"

#else

#include <stdexcept>

namespace duckdb_hive {

//! DuckDB's exception types and values, so a C-API build can map them one to one
enum class ExceptionType : uint8_t {
	INVALID = 0,
	OUT_OF_RANGE = 1,
	CONVERSION = 2,
	UNKNOWN_TYPE = 3,
	DECIMAL = 4,
	MISMATCH_TYPE = 5,
	DIVIDE_BY_ZERO = 6,
	OBJECT_SIZE = 7,
	INVALID_TYPE = 8,
	SERIALIZATION = 9,
	TRANSACTION = 10,
	NOT_IMPLEMENTED = 11,
	EXPRESSION = 12,
	CATALOG = 13,
	PARSER = 14,
	PLANNER = 15,
	SCHEDULER = 16,
	EXECUTOR = 17,
	CONSTRAINT = 18,
	INDEX = 19,
	STAT = 20,
	CONNECTION = 21,
	SYNTAX = 22,
	SETTINGS = 23,
	BINDER = 24,
	NETWORK = 25,
	OPTIMIZER = 26,
	NULL_POINTER = 27,
	IO = 28,
	INTERRUPT = 29,
	FATAL = 30,
	INTERNAL = 31,
	INVALID_INPUT = 32,
	OUT_OF_MEMORY = 33,
	PERMISSION = 34,
	PARAMETER_NOT_RESOLVED = 35,
	PARAMETER_NOT_ALLOWED = 36,
	DEPENDENCY = 37,
	HTTP = 38,
	MISSING_EXTENSION = 39,
	AUTOLOAD = 40,
	SEQUENCE = 41,
	INVALID_CONFIGURATION = 42,
	DATA_CORRUPTION = 43,
	RESOURCE_IN_USE = 44
};

//! As DuckDB's: what() is a JSON object with the exception type and message, which ErrorData reads back
class Exception : public std::runtime_error {
public:
	Exception(ExceptionType exception_type, const string &message);
	Exception(const unordered_map<string, string> &extra_info, ExceptionType exception_type, const string &message);

	template <typename... ARGS>
	static string ConstructMessage(const string &msg, ARGS const &...params) {
		return StringUtil::Format(msg, params...);
	}
	static string ExceptionTypeToString(ExceptionType type);
	static ExceptionType StringToExceptionType(const string &type);
	static string ToJSON(ExceptionType type, const string &message);
	static string ToJSON(const unordered_map<string, string> &extra_info, ExceptionType type, const string &message);
};

#define HIVE_STANDALONE_EXCEPTION(NAME, TYPE)                                                                          \
	class NAME : public Exception {                                                                                    \
	public:                                                                                                            \
		explicit NAME(const string &msg) : Exception(ExceptionType::TYPE, msg) {                                       \
		}                                                                                                              \
		template <typename... ARGS>                                                                                    \
		explicit NAME(const string &msg, ARGS &&...params) : NAME(ConstructMessage(msg, params...)) {                  \
		}                                                                                                              \
	}

#define HIVE_STANDALONE_EXCEPTION_WITH_INFO(NAME, TYPE)                                                                \
	class NAME : public Exception {                                                                                    \
	public:                                                                                                            \
		explicit NAME(const string &msg) : Exception(ExceptionType::TYPE, msg) {                                       \
		}                                                                                                              \
		explicit NAME(const unordered_map<string, string> &extra_info, const string &msg)                              \
		    : Exception(extra_info, ExceptionType::TYPE, msg) {                                                        \
		}                                                                                                              \
		template <typename... ARGS>                                                                                    \
		explicit NAME(const string &msg, ARGS &&...params) : NAME(ConstructMessage(msg, params...)) {                  \
		}                                                                                                              \
		template <typename... ARGS>                                                                                    \
		explicit NAME(const unordered_map<string, string> &extra_info, const string &msg, ARGS &&...params)            \
		    : NAME(extra_info, ConstructMessage(msg, params...)) {                                                     \
		}                                                                                                              \
	}

HIVE_STANDALONE_EXCEPTION(BinderException, BINDER);
HIVE_STANDALONE_EXCEPTION(CatalogException, CATALOG);
HIVE_STANDALONE_EXCEPTION(ConstraintException, CONSTRAINT);
HIVE_STANDALONE_EXCEPTION(ConversionException, CONVERSION);
HIVE_STANDALONE_EXCEPTION(DependencyException, DEPENDENCY);
HIVE_STANDALONE_EXCEPTION_WITH_INFO(InternalException, INTERNAL);
HIVE_STANDALONE_EXCEPTION_WITH_INFO(InvalidConfigurationException, INVALID_CONFIGURATION);
HIVE_STANDALONE_EXCEPTION_WITH_INFO(InvalidInputException, INVALID_INPUT);
HIVE_STANDALONE_EXCEPTION_WITH_INFO(IOException, IO);
HIVE_STANDALONE_EXCEPTION_WITH_INFO(NotImplementedException, NOT_IMPLEMENTED);
HIVE_STANDALONE_EXCEPTION(OutOfRangeException, OUT_OF_RANGE);
HIVE_STANDALONE_EXCEPTION(ParserException, PARSER);
HIVE_STANDALONE_EXCEPTION(PermissionException, PERMISSION);
HIVE_STANDALONE_EXCEPTION(SerializationException, SERIALIZATION);
HIVE_STANDALONE_EXCEPTION(TransactionException, TRANSACTION);

class InterruptException : public Exception {
public:
	static constexpr const char *INTERRUPT_MESSAGE = "Interrupted!";
	InterruptException() : InterruptException(INTERRUPT_MESSAGE) {
	}
	explicit InterruptException(const string &message) : Exception(ExceptionType::INTERRUPT, message) {
	}
};

#undef HIVE_STANDALONE_EXCEPTION_WITH_INFO
#undef HIVE_STANDALONE_EXCEPTION

class ErrorData {
public:
	ErrorData();
	ErrorData(const std::exception &ex); // NOLINT: allow implicit construction from exception
	ErrorData(ExceptionType type, const string &raw_message);
	explicit ErrorData(const string &raw_message);

	[[noreturn]] void Throw(const string &prepended_message = "") const;
	const ExceptionType &Type() const {
		return type;
	}
	const string &Message() const {
		return final_message;
	}
	const string &RawMessage() const {
		return raw_message;
	}
	bool HasError() const {
		return initialized;
	}
	const unordered_map<string, string> &ExtraInfo() const {
		return extra_info;
	}

private:
	bool initialized;
	ExceptionType type;
	string raw_message;
	string final_message;
	unordered_map<string, string> extra_info;
};

} // namespace duckdb_hive

#endif
