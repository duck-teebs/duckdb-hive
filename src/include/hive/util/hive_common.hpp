//===----------------------------------------------------------------------===//
//                         DuckDB
//
// hive/util/hive_common.hpp
//
//===----------------------------------------------------------------------===//

// Without HIVE_STANDALONE these are DuckDB's own types; with it, equivalents in namespace duckdb_hive for a C-API build

#pragma once

#ifndef HIVE_STANDALONE

#include "duckdb/common/assert.hpp"
#include "duckdb/common/case_insensitive_map.hpp"
#include "duckdb/common/constants.hpp"
#include "duckdb/common/helper.hpp"
#include "duckdb/common/limits.hpp"
#include "duckdb/common/map.hpp"
#include "duckdb/common/optional_idx.hpp"
#include "duckdb/common/optional_ptr.hpp"
#include "duckdb/common/pair.hpp"
#include "duckdb/common/set.hpp"
#include "duckdb/common/shared_ptr.hpp"
#include "duckdb/common/string.hpp"
#include "duckdb/common/typedefs.hpp"
#include "duckdb/common/unique_ptr.hpp"
#include "duckdb/common/unordered_map.hpp"
#include "duckdb/common/unordered_set.hpp"
#include "duckdb/common/vector.hpp"

#define HIVE_NAMESPACE duckdb

#else

#include <cassert>
#include <cstdint>
#include <functional>
#include <limits>
#include <type_traits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define HIVE_NAMESPACE duckdb_hive

#define D_ASSERT assert

namespace duckdb_hive {

using std::make_pair;
using std::map;
using std::multimap;
using std::pair;
using std::set;
using std::shared_ptr;
using std::string;
using std::unique_ptr;
using std::unordered_map;
using std::unordered_set;
using std::vector;

typedef uint64_t idx_t;
typedef int64_t row_t;
typedef uint8_t data_t;
typedef data_t *data_ptr_t;
typedef const data_t *const_data_ptr_t;

template <class T>
using reference = std::reference_wrapper<T>;

struct DConstants {
	static constexpr const idx_t INVALID_INDEX = idx_t(-1);
};

template <class T>
struct NumericLimits {
	static constexpr T Minimum() {
		return std::numeric_limits<T>::has_infinity ? -std::numeric_limits<T>::infinity()
		                                            : (std::numeric_limits<T>::lowest)();
	}
	static constexpr T Maximum() {
		return std::numeric_limits<T>::has_infinity ? std::numeric_limits<T>::infinity()
		                                            : (std::numeric_limits<T>::max)();
	}
	static constexpr bool IsSigned() {
		return std::is_signed<T>::value;
	}
	static constexpr bool IsIntegral() {
		return std::is_integral<T>::value || std::is_enum<T>::value;
	}
};

template <class T, class... ARGS>
unique_ptr<T> make_uniq(ARGS &&...args) { // NOLINT: mirror DuckDB's name
	return unique_ptr<T>(new T(std::forward<ARGS>(args)...));
}

template <class T, class... ARGS>
shared_ptr<T> make_shared_ptr(ARGS &&...args) { // NOLINT: mirror DuckDB's name
	return std::make_shared<T>(std::forward<ARGS>(args)...);
}

[[noreturn]] void ThrowInternalError(const char *message);

class optional_idx { // NOLINT: mirror DuckDB's name
public:
	constexpr optional_idx() {
	}
	// NOLINTNEXTLINE: allow implicit conversion from idx_t
	constexpr optional_idx(idx_t index_p) : index(index_p) {
	}

	static optional_idx Invalid() {
		return optional_idx();
	}
	bool IsValid() const {
		return index.has_value();
	}
	void SetInvalid() {
		index.reset();
	}
	idx_t GetIndex() const {
		if (!index.has_value()) {
			ThrowInternalError("Attempting to get the index of an optional_idx that is not set");
		}
		return *index;
	}
	bool operator==(const optional_idx &rhs) const {
		return index == rhs.index;
	}
	bool operator!=(const optional_idx &rhs) const {
		return index != rhs.index;
	}

private:
	std::optional<idx_t> index;
};

template <class T, bool SAFE = true>
class optional_ptr { // NOLINT: mirror DuckDB's name
public:
	optional_ptr() noexcept : ptr(nullptr) {
	}
	optional_ptr(T *ptr_p) : ptr(ptr_p) { // NOLINT: allow implicit creation from pointer
	}
	optional_ptr(T &ref) : ptr(&ref) { // NOLINT: allow implicit creation from reference
	}
	optional_ptr(const unique_ptr<T> &ptr_p) : ptr(ptr_p.get()) { // NOLINT: allow implicit creation from unique pointer
	}
	optional_ptr(const shared_ptr<T> &ptr_p) : ptr(ptr_p.get()) { // NOLINT: allow implicit creation from shared pointer
	}

	void CheckValid() const {
#ifdef DEBUG
		constexpr bool check = true;
#else
		constexpr bool check = SAFE;
#endif
		if (check && !ptr) {
			ThrowInternalError("Attempting to dereference an optional pointer that is not set");
		}
	}
	operator bool() const { // NOLINT: allow implicit conversion to bool
		return ptr;
	}
	T &operator*() {
		CheckValid();
		return *ptr;
	}
	const T &operator*() const {
		CheckValid();
		return *ptr;
	}
	T *operator->() {
		CheckValid();
		return ptr;
	}
	const T *operator->() const {
		CheckValid();
		return ptr;
	}
	T *get() { // NOLINT: mirror std casing
		return ptr;
	}
	const T *get() const { // NOLINT: mirror std casing
		return ptr;
	}
	T *get_mutable() const { // NOLINT: mirror DuckDB's name
		return ptr;
	}
	bool operator==(const optional_ptr<T> &rhs) const {
		return ptr == rhs.ptr;
	}
	bool operator!=(const optional_ptr<T> &rhs) const {
		return ptr != rhs.ptr;
	}

private:
	T *ptr;
};

inline char HiveCharacterToLower(char c) {
	if (c >= 'A' && c <= 'Z') {
		return static_cast<char>(c + ('a' - 'A'));
	}
	return c;
}

inline char HiveCharacterToUpper(char c) {
	if (c >= 'a' && c <= 'z') {
		return static_cast<char>(c - ('a' - 'A'));
	}
	return c;
}

//! DuckDB's StringUtil::CIHash, so case-insensitive maps hash (and iterate) the same in both builds
inline uint64_t HiveCIHash(const char *str, idx_t size) {
	uint32_t hash = 0;
	for (idx_t i = 0; i < size; i++) {
		hash += static_cast<uint32_t>(static_cast<uint8_t>(HiveCharacterToLower(str[i])));
		hash += hash << 10;
		hash ^= hash >> 6;
	}
	hash += hash << 3;
	hash ^= hash >> 11;
	hash += hash << 15;
	return hash;
}

inline bool HiveCIEquals(const char *l1, idx_t l1_size, const char *l2, idx_t l2_size) {
	if (l1_size != l2_size) {
		return false;
	}
	for (idx_t i = 0; i < l1_size; i++) {
		if (HiveCharacterToLower(l1[i]) != HiveCharacterToLower(l2[i])) {
			return false;
		}
	}
	return true;
}

inline bool HiveCILessThan(const char *s1, idx_t s1_size, const char *s2, idx_t s2_size) {
	auto length = s1_size < s2_size ? s1_size : s2_size;
	for (idx_t i = 0; i < length; i++) {
		auto u1 = static_cast<unsigned char>(HiveCharacterToUpper(s1[i]));
		auto u2 = static_cast<unsigned char>(HiveCharacterToUpper(s2[i]));
		if (u1 != u2) {
			return u1 < u2;
		}
	}
	return s1_size < s2_size;
}

struct CaseInsensitiveStringHashFunction {
	uint64_t operator()(const string &str) const {
		return HiveCIHash(str.data(), str.size());
	}
};

struct CaseInsensitiveStringEquality {
	bool operator()(const string &a, const string &b) const {
		return HiveCIEquals(a.data(), a.size(), b.data(), b.size());
	}
};

struct CaseInsensitiveStringCompare {
	bool operator()(const string &a, const string &b) const {
		return HiveCILessThan(a.data(), a.size(), b.data(), b.size());
	}
};

template <typename T>
using case_insensitive_map_t = // NOLINT: mirror DuckDB's name
    unordered_map<string, T, CaseInsensitiveStringHashFunction, CaseInsensitiveStringEquality>;

using case_insensitive_set_t = // NOLINT: mirror DuckDB's name
    unordered_set<string, CaseInsensitiveStringHashFunction, CaseInsensitiveStringEquality>;

template <typename T>
using case_insensitive_tree_t = map<string, T, CaseInsensitiveStringCompare>; // NOLINT: mirror DuckDB's name

} // namespace duckdb_hive

#endif
