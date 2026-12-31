#pragma once

#include "hive/core/hive_location.hpp"

#include "duckdb/common/open_file_info.hpp"
#include "duckdb/common/optional_idx.hpp"
#include "duckdb/common/path.hpp"
#include "duckdb/common/string.hpp"
#include "duckdb/common/unique_ptr.hpp"
#include "duckdb/common/vector.hpp"

namespace duckdb {
class FileSystem;
class MultiFileList;

//! The hive directory of a partition relative to its table: the HivePartitionComponent of each key
Path HivePartitionDirectory(const vector<string> &keys, const vector<string> &values);
//! The size the listing reported for a file, when it reported one. S3 and the local filesystem both carry it, so the
//! bytes of a table are known from the listing alone, without opening anything
optional_idx ListedFileSize(const OpenFileInfo &file);
//! Whether a listed file below 'prefix' is a data file of a Hive table: IsDataFilePath, and not empty
bool IsDataFile(const OpenFileInfo &file, const string &prefix);

//! Whether listing a location would read it as a glob pattern (*, ? or [), which misses its own files and matches
//! those of other prefixes
bool LocationHasGlob(const string &location);
//! Every file below a location, recursively; empty when there are none. Check LocationHasGlob first
unique_ptr<MultiFileList> ListLocation(FileSystem &fs, const string &location);

} // namespace duckdb
