#!/usr/bin/env bash
# Builds the layers shared with a C-API build without DuckDB on the include path, and runs the hive/util tests both
# standalone and against libduckdb so the two implementations must agree.
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD="${BUILD:-release}"
CXX="${CXX:-c++}"
CXXFLAGS=(-std=c++17 -O1 -Wall -Wextra -Werror)
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

# The shim's own implementations, built only standalone
SHIM_SOURCES=(src/hive/util/standalone)
# Sources and headers that must build without DuckDB, built standalone and against DuckDB
PURE_SOURCES=(
	src/hive/core/helpers.cpp
	src/hive/core/hive_info.cpp
	src/hive/core/hive_location.cpp
	src/hive/core/hive_statistics.cpp
	src/hive/core/hive_table_format.cpp
	src/hive/core/hive_timestamp_formats.cpp
	src/hive/core/hive_types.cpp
	src/hive/core/readers/hive_csv_options.cpp
	src/hive/core/readers/hive_json_options.cpp
)
# DuckDB-bound halves the tests against libduckdb compare the pure ones with
DUCKDB_SOURCES=(src/hive/core/hive_types_duckdb.cpp)
PURE_HEADERS=(
	src/include/hive/util
	src/include/hive/core/helpers.hpp
	src/include/hive/core/hive_info.hpp
	src/include/hive/core/hive_location.hpp
	src/include/hive/core/hive_serde.hpp
	src/include/hive/core/hive_statistics.hpp
	src/include/hive/core/hive_table_format.hpp
	src/include/hive/core/hive_timestamp_formats.hpp
	src/include/hive/core/hive_types.hpp
	src/include/hive/core/readers/hive_csv_options.hpp
	src/include/hive/core/readers/hive_json_options.hpp
)

for path in "${SHIM_SOURCES[@]}" "${PURE_SOURCES[@]}" "${PURE_HEADERS[@]}" "${DUCKDB_SOURCES[@]}"; do
	if [ ! -e "$path" ]; then
		echo "listed shared layer does not exist: $path"
		exit 1
	fi
done

# hive/util/*.hpp may include DuckDB outside HIVE_STANDALONE; nothing else may, by any path
violations="$(grep -rnE '#[[:space:]]*include[[:space:]]*[<"][^>"]*duckdb' "${SHIM_SOURCES[@]}" "${PURE_SOURCES[@]}" \
	"${PURE_HEADERS[@]}" --include='*.cpp' --include='*.hpp' |
	grep -vE '^src/include/hive/util/[a-z_]+\.hpp:[0-9]+:#include "duckdb/' || [ $? -eq 1 ])"
if [ -n "$violations" ]; then
	echo "DuckDB includes are not allowed in a shared layer:"
	echo "$violations"
	exit 1
fi

# What the preprocessor actually includes, so no spelling of an include path gets around the check above
duckdb_dir="$(cd duckdb && pwd -P)"
while IFS= read -r file; do
	while IFS= read -r dependency; do
		if [[ "$(realpath "$dependency")" == "$duckdb_dir"/* ]]; then
			echo "$file includes $dependency from DuckDB"
			exit 1
		fi
	done < <("$CXX" -std=c++17 -DHIVE_STANDALONE -Isrc/include -x c++ -fsyntax-only -H "$file" 2>&1 >/dev/null |
		sed -n 's/^\.\.* //p')
done < <(find "${SHIM_SOURCES[@]}" "${PURE_SOURCES[@]}" "${PURE_HEADERS[@]}" \( -name '*.cpp' -o -name '*.hpp' \) | sort)

headers="$(find "${PURE_HEADERS[@]}" -name '*.hpp' | sort)"
for header in $headers; do
	include="${header#src/include/}"
	echo "#include \"$include\"" | "$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include -x c++ -fsyntax-only -
done
echo "standalone headers compile on their own"

shim_sources="$(find "${SHIM_SOURCES[@]}" -name '*.cpp' | sort)"
pure_sources="$(find "${PURE_SOURCES[@]}" -name '*.cpp' | sort)"
shim_objects=()
pure_objects=()
for file in $shim_sources; do
	shim_objects+=("$OUT/$(echo "$file" | tr '/' '_').o")
	"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include -c "$file" -o "${shim_objects[-1]}"
done
for file in $pure_sources; do
	pure_objects+=("$OUT/$(echo "$file" | tr '/' '_').o")
	"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include -c "$file" -o "${pure_objects[-1]}"
done
echo "standalone build of $((${#shim_objects[@]} + ${#pure_objects[@]})) file(s)"
"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include test/cpp/test_hive_util.cpp "${shim_objects[@]}" -lpthread \
	-o "$OUT/test_standalone"
"$OUT/test_standalone"
"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include test/cpp/test_hive_core.cpp "${pure_objects[@]}" \
	"${shim_objects[@]}" -lpthread -o "$OUT/test_core_standalone"
"$OUT/test_core_standalone"

LIBDUCKDB=""
for candidate in "build/$BUILD/src/libduckdb.so" "build/$BUILD/src/libduckdb.dylib"; do
	if [ -f "$candidate" ]; then
		LIBDUCKDB="$candidate"
	fi
done
if [ -z "$LIBDUCKDB" ]; then
	if [ "${ALLOW_MISSING_LIBDUCKDB:-0}" = 1 ]; then
		echo "skipping the run against DuckDB: no libduckdb in build/$BUILD/src"
		exit 0
	fi
	echo "no libduckdb in build/$BUILD/src: build DuckDB first, set BUILD, or set ALLOW_MISSING_LIBDUCKDB=1"
	exit 1
fi
DUCKDB_FLAGS=()
symbols="$(nm -D "$LIBDUCKDB" 2>/dev/null || true)$(nm "$LIBDUCKDB" 2>/dev/null || true)"
if [[ "$symbols" == *__asan_init* ]]; then
	DUCKDB_FLAGS+=(-fsanitize=address)
fi
for header in $headers; do
	include="${header#src/include/}"
	echo "#include \"$include\"" |
		"$CXX" "${CXXFLAGS[@]}" -Wno-unused-parameter -Isrc/include -Iduckdb/src/include -x c++ -fsyntax-only -
done
echo "the same tests against $LIBDUCKDB"
"$CXX" "${CXXFLAGS[@]}" ${DUCKDB_FLAGS[@]+"${DUCKDB_FLAGS[@]}"} -Wno-unused-parameter -Isrc/include -Iduckdb/src/include \
	test/cpp/test_hive_util.cpp "$LIBDUCKDB" -Wl,-rpath,"$(cd "$(dirname "$LIBDUCKDB")" && pwd)" -lpthread \
	-o "$OUT/test_duckdb"
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_container_overflow=0}"
"$OUT/test_duckdb"
DUCKDB_INCLUDES=(-Isrc/include -Iduckdb/src/include -Iduckdb/third_party/utf8proc/include)
duckdb_objects=()
for file in $pure_sources "${DUCKDB_SOURCES[@]}"; do
	duckdb_objects+=("$OUT/duckdb_$(echo "$file" | tr '/' '_').o")
	"$CXX" "${CXXFLAGS[@]}" ${DUCKDB_FLAGS[@]+"${DUCKDB_FLAGS[@]}"} -Wno-unused-parameter "${DUCKDB_INCLUDES[@]}" -c \
		"$file" -o "${duckdb_objects[-1]}"
done
"$CXX" "${CXXFLAGS[@]}" ${DUCKDB_FLAGS[@]+"${DUCKDB_FLAGS[@]}"} -Wno-unused-parameter "${DUCKDB_INCLUDES[@]}" \
	test/cpp/test_hive_core.cpp ${duckdb_objects[@]+"${duckdb_objects[@]}"} "$LIBDUCKDB" \
	-Wl,-rpath,"$(cd "$(dirname "$LIBDUCKDB")" && pwd)" -lpthread -o "$OUT/test_core_duckdb"
"$OUT/test_core_duckdb"

# Format and ParseJSONMap over many inputs must print the same, also under a locale with a decimal comma
"$OUT/test_standalone" --dump >"$OUT/dump_standalone.txt"
"$OUT/test_duckdb" --dump >"$OUT/dump_duckdb.txt"
diff "$OUT/dump_duckdb.txt" "$OUT/dump_standalone.txt" | head -20
cmp -s "$OUT/dump_duckdb.txt" "$OUT/dump_standalone.txt"
echo "standalone and DuckDB agree on $(wc -l <"$OUT/dump_duckdb.txt") Format and JSON results"
if localedef -i de_DE -f UTF-8 "$OUT/de_DE.UTF-8" >/dev/null 2>&1; then
	LOCPATH="$OUT" "$OUT/test_standalone" --dump de_DE.UTF-8 >"$OUT/dump_locale.txt"
	diff "$OUT/dump_duckdb.txt" "$OUT/dump_locale.txt" | head -20
	cmp -s "$OUT/dump_duckdb.txt" "$OUT/dump_locale.txt"
	echo "and so does the standalone build under de_DE.UTF-8"
else
	echo "skipping the locale check: localedef can not build de_DE.UTF-8"
fi

# The core gives the same results in both builds
"$OUT/test_core_standalone" --dump >"$OUT/core_standalone.txt"
"$OUT/test_core_duckdb" --dump >"$OUT/core_duckdb.txt"
diff "$OUT/core_duckdb.txt" "$OUT/core_standalone.txt" | head -20
cmp -s "$OUT/core_duckdb.txt" "$OUT/core_standalone.txt"
echo "standalone and DuckDB agree on $(wc -l <"$OUT/core_duckdb.txt") core results"
