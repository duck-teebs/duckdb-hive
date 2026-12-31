//===----------------------------------------------------------------------===//
//                         DuckDB
//
// hive/util/hive_mutex.hpp
//
//===----------------------------------------------------------------------===//

#pragma once

#include "hive/util/hive_common.hpp"

#ifndef HIVE_STANDALONE

#include "duckdb/common/mutex.hpp"
#include "duckdb/common/thread_annotation.hpp"
#include "duckdb/common/thread_annotation/mutex.hpp"

#else

#include <chrono>
#include <mutex>
#include <shared_mutex>

#if defined(__clang__) && (!defined(SWIG))
#define DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(x) __attribute__((x))
#else
#define DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(x)
#endif

#define DUCKDB_CAPABILITY(x)               DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(capability(x))
#define DUCKDB_SCOPED_CAPABILITY           DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(scoped_lockable)
#define DUCKDB_GUARDED_BY(x)               DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(guarded_by(x))
#define DUCKDB_PT_GUARDED_BY(x)            DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(pt_guarded_by(x))
#define DUCKDB_REQUIRES(...)               DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(requires_capability(__VA_ARGS__))
#define DUCKDB_REQUIRES_SHARED(...)        DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(requires_shared_capability(__VA_ARGS__))
#define DUCKDB_ACQUIRE(...)                DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(acquire_capability(__VA_ARGS__))
#define DUCKDB_ACQUIRE_SHARED(...)         DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(acquire_shared_capability(__VA_ARGS__))
#define DUCKDB_ACQUIRED_BEFORE(...)        DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(acquired_before(__VA_ARGS__))
#define DUCKDB_ACQUIRED_AFTER(...)         DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(acquired_after(__VA_ARGS__))
#define DUCKDB_RELEASE(...)                DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(release_capability(__VA_ARGS__))
#define DUCKDB_RELEASE_SHARED(...)         DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(release_shared_capability(__VA_ARGS__))
#define DUCKDB_RELEASE_GENERIC(...)        DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(release_generic_capability(__VA_ARGS__))
#define DUCKDB_EXCLUDES(...)               DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(locks_excluded(__VA_ARGS__))
#define DUCKDB_RETURN_CAPABILITY(x)        DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(lock_returned(x))
#define DUCKDB_TRY_ACQUIRE(...)            DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(try_acquire_capability(__VA_ARGS__))
#define DUCKDB_TRY_ACQUIRE_SHARED(...)     DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(try_acquire_shared_capability(__VA_ARGS__))
#define DUCKDB_ASSERT_CAPABILITY(x)        DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(assert_capability(x))
#define DUCKDB_ASSERT_SHARED_CAPABILITY(x) DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(assert_shared_capability(x))
#define DUCKDB_NO_THREAD_SAFETY_ANALYSIS   DUCKDB_THREAD_ANNOTATION_ATTRIBUTE(no_thread_safety_analysis)

namespace duckdb_hive {

class DUCKDB_CAPABILITY("mutex") annotated_mutex : public std::mutex { // NOLINT: mirror DuckDB's name
public:
	void lock() DUCKDB_ACQUIRE() { // NOLINT: mirror std casing
		std::mutex::lock();
	}
	void unlock() DUCKDB_RELEASE() { // NOLINT: mirror std casing
		std::mutex::unlock();
	}
	bool try_lock() DUCKDB_TRY_ACQUIRE(true) { // NOLINT: mirror std casing
		return std::mutex::try_lock();
	}
};

class DUCKDB_CAPABILITY("mutex") annotated_shared_mutex : public std::shared_mutex { // NOLINT: mirror DuckDB's name
public:
	void lock() DUCKDB_ACQUIRE() { // NOLINT: mirror std casing
		std::shared_mutex::lock();
	}
	void unlock() DUCKDB_RELEASE() { // NOLINT: mirror std casing
		std::shared_mutex::unlock();
	}
	bool try_lock() DUCKDB_TRY_ACQUIRE(true) { // NOLINT: mirror std casing
		return std::shared_mutex::try_lock();
	}
	void lock_shared() DUCKDB_ACQUIRE_SHARED() { // NOLINT: mirror std casing
		std::shared_mutex::lock_shared();
	}
	void unlock_shared() DUCKDB_RELEASE_SHARED() { // NOLINT: mirror std casing
		std::shared_mutex::unlock_shared();
	}
	bool try_lock_shared() DUCKDB_TRY_ACQUIRE_SHARED(true) { // NOLINT: mirror std casing
		return std::shared_mutex::try_lock_shared();
	}
};

namespace internal {
template <typename M>
struct std_mutex {
	using type = M;
};
template <>
struct std_mutex<annotated_mutex> {
	using type = std::mutex;
};
template <>
struct std_mutex<annotated_shared_mutex> {
	using type = std::shared_mutex;
};
template <typename M>
using std_mutex_t = typename std_mutex<M>::type;
} // namespace internal

template <typename M>
class DUCKDB_SCOPED_CAPABILITY annotated_lock_guard // NOLINT: mirror DuckDB's name
    : public std::lock_guard<internal::std_mutex_t<M>> {
	using Impl = std::lock_guard<internal::std_mutex_t<M>>;

public:
	explicit annotated_lock_guard(M &m) DUCKDB_ACQUIRE(m) : Impl(m) {
	}
	annotated_lock_guard(M &m, std::adopt_lock_t t) DUCKDB_REQUIRES(m) : Impl(m, t) {
	}
	annotated_lock_guard(const annotated_lock_guard &) = delete;
	annotated_lock_guard &operator=(const annotated_lock_guard &) = delete;
	~annotated_lock_guard() DUCKDB_RELEASE() = default;
};

template <typename M>
class DUCKDB_SCOPED_CAPABILITY annotated_unique_lock // NOLINT: mirror DuckDB's name
    : public std::unique_lock<internal::std_mutex_t<M>> {
	using Impl = std::unique_lock<internal::std_mutex_t<M>>;

public:
	annotated_unique_lock() = default;
	explicit annotated_unique_lock(M &m) DUCKDB_ACQUIRE(m) : Impl(m) {
	}
	annotated_unique_lock(M &m, std::defer_lock_t t) noexcept DUCKDB_EXCLUDES(m) : Impl(m, t) {
	}
	annotated_unique_lock(M &m, std::try_to_lock_t t) DUCKDB_TRY_ACQUIRE(true, m) : Impl(m, t) {
	}
	annotated_unique_lock(M &m, std::adopt_lock_t t) DUCKDB_REQUIRES(m) : Impl(m, t) {
	}
	annotated_unique_lock(const annotated_unique_lock &) = delete;
	annotated_unique_lock &operator=(const annotated_unique_lock &) = delete;
	annotated_unique_lock(annotated_unique_lock &&) = default;
	annotated_unique_lock &operator=(annotated_unique_lock &&) = default;
	~annotated_unique_lock() DUCKDB_RELEASE() = default;

	void lock() DUCKDB_ACQUIRE() { // NOLINT: mirror std casing
		Impl::lock();
	}
	bool try_lock() DUCKDB_TRY_ACQUIRE(true) { // NOLINT: mirror std casing
		return Impl::try_lock();
	}
	template <typename R, typename P>
	bool try_lock_for(const std::chrono::duration<R, P> &timeout) DUCKDB_TRY_ACQUIRE(true) { // NOLINT
		return Impl::try_lock_for(timeout);
	}
	template <typename C, typename D>
	bool try_lock_until(const std::chrono::time_point<C, D> &timeout) DUCKDB_TRY_ACQUIRE(true) { // NOLINT
		return Impl::try_lock_until(timeout);
	}
	void unlock() DUCKDB_RELEASE() { // NOLINT: mirror std casing
		Impl::unlock();
	}
};

template <typename M>
class DUCKDB_SCOPED_CAPABILITY annotated_shared_lock // NOLINT: mirror DuckDB's name
    : public std::shared_lock<internal::std_mutex_t<M>> {
	using Impl = std::shared_lock<internal::std_mutex_t<M>>;

public:
	annotated_shared_lock() = default;
	explicit annotated_shared_lock(M &m) DUCKDB_ACQUIRE_SHARED(m) : Impl(m) {
	}
	annotated_shared_lock(M &m, std::defer_lock_t t) noexcept DUCKDB_EXCLUDES(m) : Impl(m, t) {
	}
	annotated_shared_lock(M &m, std::try_to_lock_t t) DUCKDB_TRY_ACQUIRE_SHARED(true, m) : Impl(m, t) {
	}
	annotated_shared_lock(M &m, std::adopt_lock_t t) DUCKDB_REQUIRES_SHARED(m) : Impl(m, t) {
	}
	annotated_shared_lock(const annotated_shared_lock &) = delete;
	annotated_shared_lock &operator=(const annotated_shared_lock &) = delete;
	annotated_shared_lock(annotated_shared_lock &&) = default;
	annotated_shared_lock &operator=(annotated_shared_lock &&) = default;
	~annotated_shared_lock() DUCKDB_RELEASE() = default;

	void lock() DUCKDB_ACQUIRE_SHARED() { // NOLINT: mirror std casing
		Impl::lock();
	}
	bool try_lock() DUCKDB_TRY_ACQUIRE_SHARED(true) { // NOLINT: mirror std casing
		return Impl::try_lock();
	}
	void unlock() DUCKDB_RELEASE() { // NOLINT: mirror std casing
		Impl::unlock();
	}
};

using mutex = std::mutex;
template <typename M = std::mutex>
using lock_guard = std::lock_guard<M>;
template <typename M = std::mutex>
using unique_lock = std::unique_lock<M>;

} // namespace duckdb_hive

#endif
