#pragma once

#include "hive/util/hive_common.hpp"

namespace HIVE_NAMESPACE {

//! The partition value and directory name Hive stores NULL as
static constexpr const char *HIVE_DEFAULT_PARTITION_NAME = "__HIVE_DEFAULT_PARTITION__";

//! A location to compare with other locations: s3a://, s3n:// and S3:// name the same bucket and key as s3://, and a
//! trailing slash is dropped. Only for comparing; files are listed and read at the location as registered.
string ComparableLocation(const string &location);
//! Whether one comparable location holds the other, so that files of one are files of the other
bool LocationsOverlap(const string &a, const string &b);
//! A partition key or value as DuckDB's HivePartitioning::Escape writes it: every byte but ASCII letters, digits and
//! '_', '-', '~', '.' percent-encoded
string HivePartitionEscape(const string &input);
//! HivePartitioning::EscapeValue: HivePartitionEscape, with the first character of a value that would name the NULL
//! directory (ignoring case) percent-encoded too
string HivePartitionEscapeValue(const string &input);
//! HivePartitioning::Unescape: '%' and two hex digits decoded; throws InvalidInputException when the result is not
//! valid UTF-8
string HivePartitionUnescape(const string &input);
//! The '<key>=<value>' directory of a partition key relative to its parent, escaped, with a metastore value of
//! __HIVE_DEFAULT_PARTITION__ (NULL) kept as is
string HivePartitionComponent(const string &key, const string &value);
//! The key and value of a '<key>=<value>' component of a partition directory or name, unescaped; false without '='
bool ParseHivePartitionComponent(const string &component, string &key, string &value);
//! Whether a file below 'prefix' can be a data file of a Hive table by its path: no component below 'prefix' is
//! hidden (starting with '_' or '.', as Spark's _SUCCESS) and it is no directory marker (<name>_$folder$, as EMR and S3
//! tools write next to a directory)
bool IsDataFilePath(const string &path, const string &prefix);

} // namespace HIVE_NAMESPACE
