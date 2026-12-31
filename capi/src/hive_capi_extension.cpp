#include "duckdb_cpp_extension.hpp"
#include "hive_capi.hpp"

using namespace duckdb::cxx;

namespace hive_capi {

namespace {

enum PlanArgument : idx_t {
	ARG_ROOT,
	ARG_SCHEMA,
	ARG_PARTITION_KEYS,
	ARG_PARTITIONS,
	ARG_FORMAT,
	ARG_DELIM,
	ARG_QUOTE,
	ARG_ESCAPE,
	ARG_HEADER,
	ARG_NULLSTR,
	ARG_IGNORE_ERRORS,
	ARG_METASTORE,
	ARG_LISTING,
	ARG_PARALLEL,
	ARG_COUNT
};

const char *const PLAN_ARGUMENT_NAMES[] = {"root",          "schema",    "partition_keys", "partitions", "format",
                                           "delim",         "quote",     "escape",         "header",     "nullstr",
                                           "ignore_errors", "metastore", "listing",        "parallel"};

auto TypeOf(const Value &value) -> LogicalTypeId {
	return value.GetLogicalType().GetTypeId();
}

auto AsText(const Value &value) -> std::string {
	if (TypeOf(value) == LogicalTypeId::VARCHAR) {
		return std::string(value.Get<varchar_t>().view());
	}
	return value.ToText();
}

auto OptionalText(const Value &value) -> std::optional<std::string> {
	if (value.IsNull()) {
		return std::nullopt;
	}
	return AsText(value);
}

auto OptionalBool(const Value &value, const char *name) -> std::optional<bool> {
	if (value.IsNull()) {
		return std::nullopt;
	}
	if (TypeOf(value) != LogicalTypeId::BOOLEAN) {
		throw BinderException(std::string("hive_scan_c_api: '") + name + "' must be a boolean");
	}
	return value.Get<bool>();
}

void ParseSchema(Factory &factory, ScanSpec &spec, const Value &schema) {
	if (schema.IsNull() || TypeOf(schema) != LogicalTypeId::STRUCT) {
		throw BinderException("hive_scan_c_api: 'schema' must be a struct of column name to type, e.g. "
		                      "{id: 'INTEGER', dt: 'VARCHAR'}");
	}
	auto type = schema.GetLogicalType();
	for (idx_t i = 0; i < type.GetStructChildCount(); i++) {
		auto name = type.GetStructChildName(i);
		auto child = schema.GetChild(i);
		if (child.IsNull()) {
			throw BinderException("hive_scan_c_api: no type given for column '" + name + "'");
		}
		// normalizes the spelling, and fails on a type that does not exist
		auto column_type = factory.ParseType(AsText(child)).ToText();
		spec.columns.push_back(Column {name, column_type});
	}
	if (spec.columns.empty()) {
		throw BinderException("hive_scan_c_api: 'schema' must name at least one column");
	}
}

void ParsePartitionKeys(ScanSpec &spec, const Value &keys) {
	if (TypeOf(keys) != LogicalTypeId::LIST) {
		throw BinderException("hive_scan_c_api: 'partition_keys' must be a list of column names");
	}
	for (idx_t i = 0; i < keys.GetChildCount(); i++) {
		spec.partition_keys.push_back(AsText(keys.GetChild(i)));
	}
}

auto FindKey(const ScanSpec &spec, const std::string &name) -> std::optional<idx_t> {
	for (idx_t k = 0; k < spec.partition_keys.size(); k++) {
		if (EqualsIgnoreCase(spec.partition_keys[k], name)) {
			return k;
		}
	}
	return std::nullopt;
}

auto JoinKeys(const std::vector<std::string> &keys) -> std::string {
	std::string result;
	for (auto &key : keys) {
		result += (result.empty() ? "" : ", ") + key;
	}
	return result;
}

void ParsePartitions(ScanSpec &spec, const Value &partitions) {
	if (TypeOf(partitions) != LogicalTypeId::LIST) {
		throw BinderException("hive_scan_c_api: 'partitions' must be a list of structs, one per partition: the "
		                      "partition columns with their values and optionally 'location'");
	}
	for (idx_t p = 0; p < partitions.GetChildCount(); p++) {
		auto partition_value = partitions.GetChild(p);
		if (partition_value.IsNull() || TypeOf(partition_value) != LogicalTypeId::STRUCT) {
			throw BinderException("hive_scan_c_api: every entry of 'partitions' must be a struct");
		}
		auto type = partition_value.GetLogicalType();
		if (spec.partition_keys.empty()) {
			for (idx_t i = 0; i < type.GetStructChildCount(); i++) {
				if (!EqualsIgnoreCase(type.GetStructChildName(i), "location")) {
					spec.partition_keys.push_back(type.GetStructChildName(i));
				}
			}
		}
		Partition partition;
		partition.values.resize(spec.partition_keys.size());
		std::vector<bool> seen(spec.partition_keys.size(), false);
		for (idx_t i = 0; i < type.GetStructChildCount(); i++) {
			auto field_name = type.GetStructChildName(i);
			auto field = partition_value.GetChild(i);
			if (EqualsIgnoreCase(field_name, "location")) {
				if (!field.IsNull()) {
					partition.location = RTrimSlash(AsText(field));
				}
				continue;
			}
			auto key_index = FindKey(spec, field_name);
			if (!key_index) {
				throw BinderException(
				    "hive_scan_c_api: '" + field_name +
				    "' is not a partition key, the partition keys are: " + JoinKeys(spec.partition_keys));
			}
			seen[*key_index] = true;
			if (!field.IsNull()) {
				partition.values[*key_index] = AsText(field);
			}
		}
		for (idx_t k = 0; k < spec.partition_keys.size(); k++) {
			if (!seen[k]) {
				throw BinderException("hive_scan_c_api: partition " + std::to_string(p + 1) +
				                      " has no value for partition key '" + spec.partition_keys[k] + "'");
			}
		}
		spec.partitions.push_back(std::move(partition));
	}
	spec.partitioned = !spec.partition_keys.empty();
}

auto ParseListing(const std::optional<std::string> &listing) -> ListingMode {
	if (!listing || Lower(*listing) == "files") {
		return ListingMode::FILES;
	}
	if (Lower(*listing) == "glob") {
		return ListingMode::GLOB;
	}
	throw BinderException("hive_scan_c_api: 'listing' must be 'files' or 'glob', not '" + *listing + "'");
}

auto ParseFormat(const std::string &format) -> FileFormat {
	auto lower = Lower(format);
	if (lower == "parquet") {
		return FileFormat::PARQUET;
	}
	if (lower == "csv") {
		return FileFormat::CSV;
	}
	if (lower == "json") {
		return FileFormat::JSON;
	}
	if (lower == "avro") {
		throw NotImplementedException("hive_scan_c_api does not read avro");
	}
	throw BinderException("Unknown Hive file format '" + format + "', expected 'parquet', 'csv', 'json' or 'avro'");
}

//! hive_scan's arguments: the schema and partitions are given
auto SpecFromArguments(Factory &factory, const std::vector<Value> &args) -> ScanSpec {
	ScanSpec spec;
	spec.root = RTrimSlash(AsText(args[ARG_ROOT]));
	spec.table_name = spec.root;
	if (spec.root.empty()) {
		throw BinderException("hive_scan_c_api: the root location must not be empty");
	}
	if (!args[ARG_FORMAT].IsNull()) {
		spec.format = ParseFormat(AsText(args[ARG_FORMAT]));
	}
	if (auto delim = OptionalText(args[ARG_DELIM])) {
		spec.csv.delimiter = *delim;
	}
	if (auto quote = OptionalText(args[ARG_QUOTE])) {
		spec.csv.quote = *quote;
	}
	if (auto escape = OptionalText(args[ARG_ESCAPE])) {
		spec.csv.escape = *escape;
	}
	if (auto header = OptionalBool(args[ARG_HEADER], "header")) {
		spec.csv.skip_lines = *header ? 1 : 0;
	}
	if (auto nullstr = OptionalText(args[ARG_NULLSTR])) {
		spec.csv.null_string = *nullstr;
	}
	if (auto ignore_errors = OptionalBool(args[ARG_IGNORE_ERRORS], "ignore_errors")) {
		spec.ignore_errors = *ignore_errors;
	}
	if (args[ARG_SCHEMA].IsNull()) {
		throw BinderException("hive_scan_c_api requires the table schema: hive_scan_c_api('s3://...', schema := {id: "
		                      "'INTEGER', dt: 'VARCHAR'})");
	}
	ParseSchema(factory, spec, args[ARG_SCHEMA]);
	auto has_keys = !args[ARG_PARTITION_KEYS].IsNull();
	auto has_partitions = !args[ARG_PARTITIONS].IsNull();
	if (has_keys) {
		ParsePartitionKeys(spec, args[ARG_PARTITION_KEYS]);
	}
	if (has_partitions) {
		ParsePartitions(spec, args[ARG_PARTITIONS]);
	}
	if (has_keys && !has_partitions) {
		throw BinderException("hive_scan_c_api: 'partition_keys' was given without 'partitions', which would read no "
		                      "rows. Pass the partitions to read, e.g. partitions := [{" +
		                      (spec.partition_keys.empty() ? std::string("dt") : spec.partition_keys[0]) +
		                      ": '...'}]; pass partitions := [] for a table that has no registered partition");
	}
	spec.partitioned = has_keys || !spec.partition_keys.empty();
	for (auto &key : spec.partition_keys) {
		bool found = false;
		for (auto &column : spec.columns) {
			if (EqualsIgnoreCase(column.name, key)) {
				found = true;
				break;
			}
		}
		if (!found) {
			throw BinderException("hive_scan_c_api: partition key '" + key + "' is not a column of the schema");
		}
	}
	return spec;
}

struct PlanBindData {
	std::string sql;
	bool operator==(const PlanBindData &other) const {
		return sql == other.sql;
	}
};

void PlanBind(ScalarFunction::BindInput &input) {
	auto &context = input.GetContext();
	auto &factory = context.GetFactory();
	std::vector<Value> args;
	for (idx_t i = 0; i < ARG_COUNT; i++) {
		auto value = input.TryGetConstantArgument(i);
		if (!value) {
			throw BinderException(std::string("hive_scan_c_api: '") + PLAN_ARGUMENT_NAMES[i] + "' must be a constant");
		}
		args.push_back(std::move(*value));
	}
	if (args[ARG_ROOT].IsNull()) {
		throw BinderException("hive_scan_c_api: the root location must not be NULL");
	}
	ScanSpec spec;
	if (!args[ARG_METASTORE].IsNull()) {
		for (auto i : {ARG_SCHEMA, ARG_PARTITION_KEYS, ARG_PARTITIONS, ARG_FORMAT}) {
			if (!args[i].IsNull()) {
				throw BinderException(std::string("hive_scan_c_api: '") + PLAN_ARGUMENT_NAMES[i] +
				                      "' comes from the metastore, it can not be given with 'metastore'");
			}
		}
		spec = ReadMetastoreTable(context.GetFileSystem(), AsText(args[ARG_METASTORE]), AsText(args[ARG_ROOT]));
	} else {
		spec = SpecFromArguments(factory, args);
	}
	spec.listing = ParseListing(OptionalText(args[ARG_LISTING]));
	if (auto parallel = OptionalBool(args[ARG_PARALLEL], "parallel")) {
		spec.csv.parallel = *parallel;
	}
	auto plan = BuildPlan(context, std::move(spec));
	auto id = PlanRegistry::Get().Add(plan);
	input.SetBindData<PlanBindData>(PlanBindData {GenerateSQL(*plan, id)});
}

void PlanExec(ScalarFunction::ExecInput &input) {
	auto &sql = input.GetBindData<PlanBindData>().sql;
	auto result = input.GetResult();
	for (idx_t row = 0; row < input.GetRowCount(); row++) {
		result.AssignString(row, sql);
	}
}

//! The plan a call names by its constant id, kept alive by the bind data of the call
struct PlanReference {
	std::shared_ptr<const ScanPlan> plan;
	std::string id;
	int64_t argument = 0;
	std::shared_ptr<Value> value;
	bool operator==(const PlanReference &other) const {
		return id == other.id && argument == other.argument;
	}
};

auto BindPlanReference(ScalarFunction::BindInput &input) -> PlanReference {
	auto id = input.TryGetConstantArgument(0);
	auto argument = input.TryGetConstantArgument(input.GetArgCount() - 1);
	if (!id || id->IsNull() || !argument || argument->IsNull()) {
		throw BinderException("hive_scan_c_api: internal functions take a constant plan id");
	}
	PlanReference reference;
	reference.id = AsText(*id);
	reference.argument = argument->Get<int64_t>();
	reference.plan = PlanRegistry::Get().Find(reference.id);
	if (!reference.plan) {
		throw InvalidInputException("hive_scan_c_api: plan '" + reference.id +
		                            "' is no longer registered; re-run the query");
	}
	return reference;
}

auto Branch(const PlanReference &reference) -> idx_t {
	if (reference.argument != 0 && reference.argument != 1) {
		throw InvalidInputException("hive_scan_c_api: branch must be 0 or 1");
	}
	return static_cast<idx_t>(reference.argument);
}

void FilesBind(ScalarFunction::BindInput &input) {
	auto reference = BindPlanReference(input);
	auto &factory = input.GetContext().GetFactory();
	auto &files = reference.plan->files[Branch(reference)];
	std::vector<Value> entries;
	entries.reserve(files.size());
	auto size_type = factory.ParseType("UBIGINT");
	auto time_type = factory.ParseType("TIMESTAMP");
	for (auto &file : files) {
		std::vector<std::pair<std::string, Value>> fields;
		fields.emplace_back("filename", Value::Create(factory, varchar_t(file.path)));
		fields.emplace_back("file_size", file.size ? Value::Create(factory, static_cast<uint64_t>(*file.size))
		                                           : Value::CreateNull(factory, size_type));
		fields.emplace_back("last_modified", file.last_modified_micros
		                                         ? Value::Create(factory, timestamp_t {*file.last_modified_micros})
		                                         : Value::CreateNull(factory, time_type));
		entries.push_back(Value::CreateStruct(factory, fields));
	}
	reference.value =
	    std::make_shared<Value>(entries.empty() ? Value::CreateList(factory, factory.ParseType(FILE_STRUCT_TYPE))
	                                            : Value::CreateList(factory, entries));
	input.SetBindData<PlanReference>(std::move(reference));
}

void GlobsBind(ScalarFunction::BindInput &input) {
	auto reference = BindPlanReference(input);
	auto &factory = input.GetContext().GetFactory();
	std::vector<Value> entries;
	for (auto &glob : reference.plan->globs[Branch(reference)]) {
		entries.push_back(Value::Create(factory, varchar_t(glob)));
	}
	reference.value = std::make_shared<Value>(entries.empty() ? Value::CreateList(factory, factory.ParseType("VARCHAR"))
	                                                          : Value::CreateList(factory, entries));
	input.SetBindData<PlanReference>(std::move(reference));
}

void ListExec(ScalarFunction::ExecInput &input) {
	auto result = input.GetResult();
	result.MakeConstant(*input.GetBindData<PlanReference>().value, input.GetRowCount());
}

void ValueBind(ScalarFunction::BindInput &input) {
	auto reference = BindPlanReference(input);
	if (reference.argument < 0 ||
	    static_cast<idx_t>(reference.argument) >= reference.plan->spec.partition_keys.size()) {
		throw InvalidInputException("hive_scan_c_api: partition key index out of range");
	}
	input.SetBindData<PlanReference>(std::move(reference));
}

auto ParentDirectory(const std::string &path) -> std::string {
	auto slash = path.rfind('/');
	return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

void ValueExec(ScalarFunction::ExecInput &input) {
	auto &reference = input.GetBindData<PlanReference>();
	auto &plan = *reference.plan;
	auto key = static_cast<idx_t>(reference.argument);
	auto files = input.GetArg(1);
	auto view = files.GetView();
	auto result = input.GetResult();
	for (idx_t row = 0; row < input.GetRowCount(); row++) {
		if (!view.IsValid(row)) {
			result.SetNull(row);
			continue;
		}
		auto path = std::string(view.Data<varchar_t>()[view.SelAt(row)].view());
		auto entry = plan.partition_of_file.find(path);
		if (entry == plan.partition_of_file.end()) {
			entry = plan.partition_of_file.find(ParentDirectory(path));
		}
		if (entry == plan.partition_of_file.end()) {
			throw InvalidInputException("hive_scan_c_api: file '" + path + "' is in no partition of the plan");
		}
		auto &value = plan.spec.partitions[entry->second].values[key];
		if (value) {
			result.AssignString(row, *value);
		} else {
			result.SetNull(row);
		}
	}
}

} // namespace

} // namespace hive_capi

using namespace hive_capi;

DUCKDB_CPP_EXTENSION_ENTRYPOINT(Extension &extension, Context &context) {
	auto &factory = context.GetFactory();
	auto any = factory.CreateType(LogicalTypeId::ANY);
	auto varchar = factory.ParseType("VARCHAR");
	auto bigint = factory.ParseType("BIGINT");

	auto plan = ScalarFunction::Create(factory);
	plan.SetName("__hive_capi_plan")
	    .SetBindCallback(PlanBind)
	    .SetExecCallback(PlanExec)
	    .SetStability(FunctionStability::CONSISTENT_WITHIN_QUERY)
	    .SetNullHandling(FunctionNullHandling::SPECIAL);
	auto plan_signature = plan.GetSignature();
	for (idx_t i = 0; i < ARG_COUNT; i++) {
		plan_signature.AddParameter(PLAN_ARGUMENT_NAMES[i], any);
	}
	plan_signature.SetReturnType(varchar);
	plan.GetDocs().SetDescription("Plans a hive_scan_c_api call into a query over read_x; internal");
	extension.Register(plan);

	auto files = ScalarFunction::Create(factory);
	files.SetName("__hive_capi_files")
	    .SetBindCallback(FilesBind)
	    .SetExecCallback(ListExec)
	    .SetStability(FunctionStability::CONSISTENT);
	files.GetSignature()
	    .AddParameter("plan", varchar)
	    .AddParameter("branch", bigint)
	    .SetReturnType(factory.ParseType(std::string(FILE_STRUCT_TYPE) + "[]"));
	files.GetDocs().SetDescription("The files of a hive_scan_c_api plan with their metadata; internal");
	extension.Register(files);

	auto globs = ScalarFunction::Create(factory);
	globs.SetName("__hive_capi_globs")
	    .SetBindCallback(GlobsBind)
	    .SetExecCallback(ListExec)
	    .SetStability(FunctionStability::CONSISTENT);
	globs.GetSignature()
	    .AddParameter("plan", varchar)
	    .AddParameter("branch", bigint)
	    .SetReturnType(factory.ParseType("VARCHAR[]"));
	globs.GetDocs().SetDescription("The partition globs of a hive_scan_c_api plan; internal");
	extension.Register(globs);

	auto value = ScalarFunction::Create(factory);
	value.SetName("__hive_capi_value")
	    .SetBindCallback(ValueBind)
	    .SetExecCallback(ValueExec)
	    .SetStability(FunctionStability::CONSISTENT)
	    .SetFallibility(FunctionFallibility::INFALLIBLE)
	    .SetNullHandling(FunctionNullHandling::SPECIAL);
	value.GetSignature()
	    .AddParameter("plan", varchar)
	    .AddParameter("file", varchar)
	    .AddParameter("key", bigint)
	    .SetReturnType(varchar);
	value.GetDocs().SetDescription("The value of a partition key of a file of a hive_scan_c_api plan; internal");
	extension.Register(value);

	auto macro = MacroFunction::CreateTable(factory);
	macro.SetName("hive_scan_c_api");
	std::string body = "SELECT * FROM query(__hive_capi_plan(";
	auto signature = macro.GetSignature();
	for (idx_t i = 0; i < ARG_COUNT; i++) {
		body += (i == 0 ? "" : ", ") + std::string(PLAN_ARGUMENT_NAMES[i]);
		if (i == ARG_ROOT) {
			signature.AddParameter(PLAN_ARGUMENT_NAMES[i], any);
		} else {
			signature.AddParameter(PLAN_ARGUMENT_NAMES[i], any, Value::CreateNull(factory, varchar));
		}
	}
	body += "))";
	macro.SetBody(body);
	macro.GetDocs().SetDescription(
	    "Reads a Hive-partitioned table from its root location and partitions (as hive_scan does), or from a "
	    "DuckDB-file metastore with metastore := 'path', through read_parquet / read_csv / read_json");
	extension.Register(macro);
}
