#include "hive_capi.hpp"

#include <algorithm>
#include <cctype>
#include <mutex>

namespace hive_capi {

using namespace duckdb::cxx;

namespace {

//! Hive's FileUtils.charToEscape (on non-Windows file systems)
bool HiveNeedsEscape(unsigned char c) {
	if (c >= 0x01 && c < 0x20) {
		return true;
	}
	switch (c) {
	case '"':
	case '#':
	case '%':
	case '\'':
	case '*':
	case '/':
	case ':':
	case '=':
	case '?':
	case '\\':
	case 0x7F:
	case '{':
	case '[':
	case ']':
	case '^':
		return true;
	default:
		return false;
	}
}

} // namespace

auto HiveEscapePathName(const std::string &value) -> std::string {
	static constexpr const char *HEX = "0123456789ABCDEF";
	std::string result;
	result.reserve(value.size());
	for (auto ch : value) {
		auto c = static_cast<unsigned char>(ch);
		if (HiveNeedsEscape(c)) {
			result += '%';
			result += HEX[c >> 4];
			result += HEX[c & 0xF];
		} else {
			result += ch;
		}
	}
	return result;
}

auto HivePartitionDirectory(const std::vector<std::string> &keys, const std::vector<std::optional<std::string>> &values)
    -> std::string {
	std::string result;
	for (idx_t i = 0; i < keys.size(); i++) {
		if (i > 0) {
			result += '/';
		}
		result += HiveEscapePathName(keys[i]);
		result += '=';
		// Hive writes the empty string as the default partition too
		if (!values[i] || values[i]->empty()) {
			result += "__HIVE_DEFAULT_PARTITION__";
		} else {
			result += HiveEscapePathName(*values[i]);
		}
	}
	return result;
}

auto Lower(std::string text) -> std::string {
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
	return text;
}

auto EqualsIgnoreCase(const std::string &a, const std::string &b) -> bool {
	return Lower(a) == Lower(b);
}

auto RTrimSlash(std::string path) -> std::string {
	while (path.size() > 1 && path.back() == '/') {
		path.pop_back();
	}
	return path;
}

auto JoinPath(const std::string &a, const std::string &b) -> std::string {
	if (a.empty()) {
		return b;
	}
	if (a.back() == '/') {
		return a + b;
	}
	return a + "/" + b;
}

auto HiveTypeToDuckDB(const std::string &hive_type) -> std::string {
	auto type = Lower(hive_type);
	type.erase(std::remove_if(type.begin(), type.end(), [](unsigned char c) { return std::isspace(c); }), type.end());
	if (type == "string" || type.rfind("varchar", 0) == 0 || type.rfind("char", 0) == 0) {
		return "VARCHAR";
	}
	if (type == "int" || type == "integer") {
		return "INTEGER";
	}
	if (type == "tinyint" || type == "smallint" || type == "bigint" || type == "double" || type == "float" ||
	    type == "boolean" || type == "date" || type == "timestamp") {
		return type == "float" ? "FLOAT" : type;
	}
	if (type == "binary") {
		return "BLOB";
	}
	if (type == "decimal") {
		return "DECIMAL(10,0)";
	}
	if (type.rfind("decimal(", 0) == 0) {
		return type;
	}
	throw NotImplementedException("hive_scan_c_api: the Hive type '" + hive_type + "' is not supported");
}

auto QuoteLiteral(const std::string &text) -> std::string {
	std::string result = "'";
	for (auto c : text) {
		if (c == '\'') {
			result += "''";
		} else {
			result += c;
		}
	}
	return result + "'";
}

auto QuoteIdentifier(const std::string &name) -> std::string {
	std::string result = "\"";
	for (auto c : name) {
		if (c == '"') {
			result += "\"\"";
		} else {
			result += c;
		}
	}
	return result + "\"";
}

struct PlanRegistry::State {
	std::mutex lock;
	uint64_t next_id = 0;
	//! Plans in the order they were added; the oldest are dropped past MAX_PLANS
	std::vector<std::pair<std::string, std::shared_ptr<const ScanPlan>>> plans;
	static constexpr idx_t MAX_PLANS = 64;
};

auto PlanRegistry::Get() -> PlanRegistry & {
	// leaked: queries may still bind on other threads while the process exits
	static auto *registry = new PlanRegistry();
	return *registry;
}

auto PlanRegistry::GetState() -> State & {
	static auto *state = new State();
	return *state;
}

auto PlanRegistry::Add(std::shared_ptr<const ScanPlan> plan) -> std::string {
	auto &state = GetState();
	std::lock_guard<std::mutex> guard(state.lock);
	auto id = "p" + std::to_string(state.next_id++);
	state.plans.emplace_back(id, std::move(plan));
	if (state.plans.size() > State::MAX_PLANS) {
		state.plans.erase(state.plans.begin());
	}
	return id;
}

auto PlanRegistry::Find(const std::string &id) -> std::shared_ptr<const ScanPlan> {
	auto &state = GetState();
	std::lock_guard<std::mutex> guard(state.lock);
	for (auto &entry : state.plans) {
		if (entry.first == id) {
			return entry.second;
		}
	}
	return nullptr;
}

} // namespace hive_capi
