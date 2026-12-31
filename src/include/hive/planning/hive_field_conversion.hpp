#pragma once

#include "hive/core/readers/hive_csv_options.hpp"

#include "duckdb/common/string.hpp"
#include "duckdb/common/unique_ptr.hpp"
#include "duckdb/common/vector.hpp"

namespace duckdb {

class ClientContext;
class Expression;
class Identifier;
class ParsedExpression;
struct LogicalType;

//! The scalar function 'name' bound to 'children'
unique_ptr<Expression> BindFunction(ClientContext &context, const string &name,
                                    vector<unique_ptr<Expression>> children);

//! With serde_fields: make the reader's cast of a field's text to its column's type the options' conversion, in the
//! scan
void ConvertField(ClientContext &context, const HiveCSVOptions &options, unique_ptr<Expression> &expr);
//! With serde_fields: that conversion over the reader's column 'name', aliased as the column, in the reader call
unique_ptr<ParsedExpression> GetFieldReaderExpression(const HiveCSVOptions &options, const Identifier &name,
                                                      const LogicalType &type);

} // namespace duckdb
