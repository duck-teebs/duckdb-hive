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

# Sources and headers that must build without DuckDB
PURE_SOURCES=(src/hive/util/standalone)
PURE_HEADERS=(src/include/hive/util)

for path in "${PURE_SOURCES[@]}" "${PURE_HEADERS[@]}"; do
	if [ ! -e "$path" ]; then
		echo "listed shared layer does not exist: $path"
		exit 1
	fi
done

# hive/util/*.hpp may include DuckDB outside HIVE_STANDALONE; nothing else may, by any path
violations="$(grep -rnE '#[[:space:]]*include[[:space:]]*[<"][^>"]*duckdb' "${PURE_SOURCES[@]}" "${PURE_HEADERS[@]}" \
	--include='*.cpp' --include='*.hpp' | grep -vE '^src/include/hive/util/[a-z_]+\.hpp:[0-9]+:#include "duckdb/' ||
	[ $? -eq 1 ])"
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
done < <(find "${PURE_SOURCES[@]}" "${PURE_HEADERS[@]}" \( -name '*.cpp' -o -name '*.hpp' \) | sort)

headers="$(find "${PURE_HEADERS[@]}" -name '*.hpp' | sort)"
for header in $headers; do
	include="${header#src/include/}"
	echo "#include \"$include\"" | "$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include -x c++ -fsyntax-only -
done
echo "standalone headers compile on their own"

sources="$(find "${PURE_SOURCES[@]}" -name '*.cpp' | sort)"
objects=()
count=0
for file in $sources; do
	object="$OUT/$(echo "$file" | tr '/' '_').o"
	"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include -c "$file" -o "$object"
	objects+=("$object")
	count=$((count + 1))
done
echo "standalone build of $count file(s)"
"$CXX" "${CXXFLAGS[@]}" -DHIVE_STANDALONE -Isrc/include test/cpp/test_hive_util.cpp "${objects[@]}" -lpthread \
	-o "$OUT/test_standalone"
"$OUT/test_standalone"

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
