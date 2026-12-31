#include "hive/core/hive_location_duckdb.hpp"

#include "duckdb/common/file_system.hpp"
#include "duckdb/common/multi_file/multi_file_list.hpp"

namespace duckdb {

bool LocationHasGlob(const string &location) {
	return FileSystem::HasGlob(location);
}

unique_ptr<MultiFileList> ListLocation(FileSystem &fs, const string &location) {
	return fs.GlobFileList(location + "/**", FileGlobOptions::ALLOW_EMPTY);
}

Path HivePartitionDirectory(const vector<string> &keys, const vector<string> &values) {
	D_ASSERT(keys.size() == values.size());
	Path result;
	for (idx_t i = 0; i < keys.size(); i++) {
		result = result.Join(HivePartitionComponent(keys[i], values[i]));
	}
	return result;
}

optional_idx ListedFileSize(const OpenFileInfo &file) {
	if (!file.extended_info) {
		return optional_idx();
	}
	idx_t size;
	if (!file.extended_info->TryGetOption("file_size", size)) {
		return optional_idx();
	}
	return size;
}

bool IsDataFile(const OpenFileInfo &file, const string &prefix) {
	if (!IsDataFilePath(file.path, prefix)) {
		return false;
	}
	// a zero-byte object holds no rows in any format the reader opens
	auto size = ListedFileSize(file);
	return !size.IsValid() || size.GetIndex() > 0;
}

} // namespace duckdb
