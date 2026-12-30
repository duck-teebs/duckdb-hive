cmake_minimum_required(VERSION 3.5...3.29)

project(HiveCapiExtension)

# hive_capi is written against DuckDB's C++ API (tools/cpp/duckdb_cpp.hpp) only: it includes nothing of the engine.
# Like tpch it is built twice from the same sources, as a static archive and as hive_capi.duckdb_extension.

set_extension_version_sources(hive_capi)

set(HIVE_CAPI_INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/src/include ${DUCKDB_MODULE_BASE_DIR}/tools/cpp)

set(HIVE_CAPI_EXTENSION_FILES
    src/hive_capi_extension.cpp src/hive_capi_metastore.cpp src/hive_capi_plan.cpp
    src/hive_capi_util.cpp)

build_static_extension_capi_unstable(hive_capi "" ${HIVE_CAPI_EXTENSION_FILES})
target_include_directories(hive_capi_extension PRIVATE ${HIVE_CAPI_INCLUDE_DIRS})
target_link_libraries(hive_capi_extension duckdb_cpp_api)

if(EMSCRIPTEN OR WASM_LOADABLE_EXTENSIONS)
  build_loadable_extension_capi_unstable(
    hive_capi "" ${HIVE_CAPI_EXTENSION_FILES}
    ${DUCKDB_MODULE_BASE_DIR}/tools/cpp/duckdb_cpp.cpp)
else()
  build_loadable_extension_capi_unstable(hive_capi "" ${HIVE_CAPI_EXTENSION_FILES})
  target_link_libraries(hive_capi_loadable_extension duckdb_cpp_api_loadable)
endif()
target_compile_definitions(hive_capi_loadable_extension PRIVATE DUCKDB_CPP_API_LOADABLE)
target_include_directories(hive_capi_loadable_extension PRIVATE ${HIVE_CAPI_INCLUDE_DIRS})

install(
  TARGETS hive_capi_extension
  EXPORT "${DUCKDB_EXPORT_SET}"
  LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
  ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")
