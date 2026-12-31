#include "hive/core/helpers.hpp"

#include "hive/util/hive_exception.hpp"
#include "hive/util/hive_string.hpp"

namespace HIVE_NAMESPACE {

namespace {

enum class UTF8Error : uint8_t { NONE, BYTE_MISMATCH, INVALID_UNICODE };

//! Utf8Proc::Analyze: the first error, with continuation bytes checked before the code point they make up
UTF8Error AnalyzeUTF8(const string &value) {
	idx_t i = 0;
	while (i < value.size()) {
		auto c = static_cast<uint8_t>(value[i]);
		if (c < 0x80) {
			i++;
			continue;
		}
		idx_t extra_bytes;
		uint32_t code_point;
		uint32_t overlong_mask;
		if ((c & 0xE0) == 0xC0) {
			extra_bytes = 1;
			code_point = c & 0x1F;
			overlong_mask = 0x000780;
		} else if ((c & 0xF0) == 0xE0) {
			extra_bytes = 2;
			code_point = c & 0x0F;
			overlong_mask = 0x00F800;
		} else if ((c & 0xF8) == 0xF0) {
			extra_bytes = 3;
			code_point = c & 0x07;
			overlong_mask = 0x1F0000;
		} else {
			return UTF8Error::BYTE_MISMATCH;
		}
		if (value.size() - i < extra_bytes + 1) {
			return UTF8Error::BYTE_MISMATCH;
		}
		for (idx_t j = 1; j <= extra_bytes; j++) {
			auto next = static_cast<uint8_t>(value[i + j]);
			if ((next & 0xC0) != 0x80) {
				return UTF8Error::BYTE_MISMATCH;
			}
			code_point = (code_point << 6) | (next & 0x3F);
		}
		if ((code_point & overlong_mask) == 0 || code_point > 0x10FFFF || (code_point & 0x1FFF800) == 0xD800) {
			return UTF8Error::INVALID_UNICODE;
		}
		i += extra_bytes + 1;
	}
	return UTF8Error::NONE;
}

//! The state of DuckDB's IntegerCastData (SIMPLE) or IntegerDecimalCastData (a fraction or exponent)
template <class T>
struct IntegerCastState {
	T result = 0;
	int64_t decimal = 0;
	idx_t decimal_digits = 0;
};

bool TryAdd(int64_t left, int64_t right, int64_t &result) {
	if ((right > 0 && left > NumericLimits<int64_t>::Maximum() - right) ||
	    (right < 0 && left < NumericLimits<int64_t>::Minimum() - right)) {
		return false;
	}
	result = left + right;
	return true;
}

bool TrySubtract(int64_t left, int64_t right, int64_t &result) {
	if ((right < 0 && left > NumericLimits<int64_t>::Maximum() + right) ||
	    (right > 0 && left < NumericLimits<int64_t>::Minimum() + right)) {
		return false;
	}
	result = left - right;
	return true;
}

bool TryMultiplyByTen(int64_t value, int64_t &result) {
	if (value > NumericLimits<int64_t>::Maximum() / 10 || value < NumericLimits<int64_t>::Minimum() / 10) {
		return false;
	}
	result = value * 10;
	return true;
}

//! DuckDB's IntegerCastOperation (DECIMAL false) and IntegerDecimalCastOperation (DECIMAL true)
template <class T, bool DECIMAL>
struct IntegerCast {
	using State = IntegerCastState<T>;

	template <bool NEGATIVE>
	static bool HandleDigit(State &state, uint8_t digit) {
		if (NEGATIVE) {
			if (state.result < (NumericLimits<T>::Minimum() + digit) / 10) {
				return false;
			}
			state.result = static_cast<T>(state.result * 10 - digit);
		} else {
			if (state.result > (NumericLimits<T>::Maximum() - digit) / 10) {
				return false;
			}
			state.result = static_cast<T>(state.result * 10 + digit);
		}
		return true;
	}

	static bool HandleBaseDigit(State &state, uint8_t digit, uint8_t base) {
		if (state.result > (NumericLimits<T>::Maximum() - digit) / base) {
			return false;
		}
		state.result = static_cast<T>(state.result * base + digit);
		return true;
	}

	static bool HandleDecimal(State &state, uint8_t digit) {
		if (!DECIMAL) {
			return false;
		}
		// digits past this position can not change the result for any int16_t exponent
		static constexpr idx_t MAX_DECIMAL_DIGITS = 32768;
		if (state.decimal_digits == MAX_DECIMAL_DIGITS ||
		    state.decimal > (NumericLimits<int64_t>::Maximum() - digit) / 10) {
			return true;
		}
		state.decimal_digits++;
		state.decimal = state.decimal * 10 + digit;
		return true;
	}

	template <bool NEGATIVE>
	static bool Finalize(State &state) {
		if (!DECIMAL) {
			return true;
		}
		int64_t result = state.result;
		while (state.decimal > 10) {
			state.decimal /= 10;
			state.decimal_digits--;
		}
		bool success = true;
		if (state.decimal_digits == 1 && state.decimal >= 5) {
			success = NEGATIVE ? TrySubtract(result, 1, result) : TryAdd(result, 1, result);
		}
		state.result = static_cast<T>(result);
		return success;
	}

	template <bool NEGATIVE>
	static bool HandleExponent(State &state, int16_t exponent) {
		if (!DECIMAL) {
			return false;
		}
		int16_t e = exponent;
		if (e < 0) {
			while (e++ < 0) {
				state.decimal = state.result % 10;
				state.result /= 10;
				if (state.result == 0 && state.decimal == 0) {
					break;
				}
			}
			if (state.decimal < 0) {
				state.decimal = -state.decimal;
			}
			state.decimal_digits = 1;
			return Finalize<NEGATIVE>(state);
		}
		while (state.result != 0 && e-- > 0) {
			int64_t result;
			if (!TryMultiplyByTen(state.result, result)) {
				return false;
			}
			state.result = static_cast<T>(result);
		}
		if (state.decimal == 0) {
			return Finalize<NEGATIVE>(state);
		}
		auto shift = static_cast<int64_t>(exponent) - static_cast<int64_t>(state.decimal_digits);
		int64_t remainder = 0;
		if (shift < 0) {
			if (static_cast<uint64_t>(-shift) < 19) {
				int64_t power = 1;
				while (shift++ < 0) {
					power *= 10;
				}
				remainder = state.decimal % power;
				state.decimal /= power;
			} else {
				remainder = state.decimal;
				state.decimal = 0;
			}
		} else {
			while (shift-- > 0) {
				if (!TryMultiplyByTen(state.decimal, state.decimal)) {
					return false;
				}
			}
		}
		state.decimal_digits -= static_cast<idx_t>(exponent);
		int64_t result = state.result;
		if (NEGATIVE ? !TrySubtract(result, state.decimal, result) : !TryAdd(result, state.decimal, result)) {
			return false;
		}
		state.result = static_cast<T>(result);
		state.decimal = remainder;
		return Finalize<NEGATIVE>(state);
	}

	//! IntegerCastLoop: decimal digits after an optional sign, a fraction, trailing spaces, an exponent
	template <bool NEGATIVE>
	static bool Loop(const char *buf, idx_t len, State &state) {
		idx_t start_pos = NEGATIVE || *buf == '+' ? 1 : 0;
		idx_t pos = start_pos;
		while (pos < len) {
			if (!StringUtil::CharacterIsDigit(buf[pos])) {
				if (buf[pos] == '.') {
					bool number_before_period = pos > start_pos;
					pos++;
					idx_t start_digit = pos;
					while (pos < len) {
						if (!StringUtil::CharacterIsDigit(buf[pos])) {
							break;
						}
						if (!HandleDecimal(state, static_cast<uint8_t>(buf[pos] - '0'))) {
							return false;
						}
						pos++;
						if (pos != len && buf[pos] == '_') {
							pos++;
							if (pos == len || !StringUtil::CharacterIsDigit(buf[pos])) {
								return false;
							}
						}
					}
					if (!(number_before_period || pos > start_digit)) {
						return false;
					}
					if (pos >= len) {
						break;
					}
				}
				if (StringUtil::CharacterIsSpace(buf[pos])) {
					if (pos == start_pos) {
						return false;
					}
					while (++pos < len) {
						if (!StringUtil::CharacterIsSpace(buf[pos])) {
							return false;
						}
					}
					break;
				}
				if (DECIMAL && (buf[pos] == 'e' || buf[pos] == 'E')) {
					if (pos == start_pos) {
						return false;
					}
					pos++;
					if (pos >= len) {
						return false;
					}
					IntegerCastState<int16_t> exponent;
					auto exponent_ok = buf[pos] == '-'
					                       ? IntegerCast<int16_t, false>::Loop<true>(buf + pos, len - pos, exponent)
					                       : IntegerCast<int16_t, false>::Loop<false>(buf + pos, len - pos, exponent);
					if (!exponent_ok) {
						return false;
					}
					return HandleExponent<NEGATIVE>(state, exponent.result);
				}
				return false;
			}
			if (!HandleDigit<NEGATIVE>(state, static_cast<uint8_t>(buf[pos++] - '0'))) {
				return false;
			}
			if (pos != len && buf[pos] == '_') {
				pos++;
				if (pos == len || !StringUtil::CharacterIsDigit(buf[pos])) {
					return false;
				}
			}
		}
		if (!Finalize<NEGATIVE>(state)) {
			return false;
		}
		return pos > start_pos;
	}

	static bool IsHexDigit(char c) {
		return StringUtil::CharacterIsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
	}

	//! IntegerHexCastLoop and IntegerBinaryCastLoop, from the 'x' or 'b' of the prefix
	static bool BaseLoop(const char *buf, idx_t len, State &state, uint8_t base) {
		if (DECIMAL) {
			return false;
		}
		auto is_digit = [&](char c) {
			return base == 16 ? IsHexDigit(c) : c == '0' || c == '1';
		};
		idx_t pos = 1;
		while (pos < len) {
			auto c = StringUtil::CharacterToLower(buf[pos]);
			if (!is_digit(c)) {
				return false;
			}
			auto digit = static_cast<uint8_t>(c >= 'a' ? c - 'a' + 10 : c - '0');
			pos++;
			if (pos != len && buf[pos] == '_') {
				pos++;
				if (pos == len || !is_digit(buf[pos])) {
					return false;
				}
			}
			if (!HandleBaseDigit(state, digit, base)) {
				return false;
			}
		}
		return pos > 1;
	}

	//! TryIntegerCast, not strict
	static bool TryCast(const char *buf, idx_t len, T &result) {
		while (len > 0 && StringUtil::CharacterIsSpace(*buf)) {
			buf++;
			len--;
		}
		if (len == 0) {
			return false;
		}
		State state;
		bool success;
		if (*buf == '-') {
			success = Loop<true>(buf, len, state);
		} else if (len > 1 && *buf == '0' && (buf[1] == 'x' || buf[1] == 'X')) {
			success = BaseLoop(buf + 1, len - 1, state, 16);
		} else if (len > 1 && *buf == '0' && (buf[1] == 'b' || buf[1] == 'B')) {
			success = BaseLoop(buf + 1, len - 1, state, 2);
		} else {
			success = Loop<false>(buf, len, state);
		}
		result = state.result;
		return success;
	}
};

//! TryCast::Operation(string_t, int64_t &): a plain integer, else one with a fraction or exponent
bool TryCastToBigint(const string &value, int64_t &result) {
	return IntegerCast<int64_t, false>::TryCast(value.data(), value.size(), result) ||
	       IntegerCast<int64_t, true>::TryCast(value.data(), value.size(), result);
}

} // namespace

bool CheckUTF8(const string &value, const string &context, string &message) {
	switch (AnalyzeUTF8(value)) {
	case UTF8Error::NONE:
		return true;
	case UTF8Error::BYTE_MISMATCH:
		message = "Invalid unicode (byte sequence mismatch) detected in " + context;
		return false;
	case UTF8Error::INVALID_UNICODE:
		message = "Invalid unicode detected in " + context;
		return false;
	}
	throw InternalException("Unknown UTF-8 error");
}

bool TryParseInteger(const string &value, int64_t min, int64_t max, int64_t &result) {
	if (value.empty()) {
		return false;
	}
	string message;
	if (!CheckUTF8(value, "value construction", message)) {
		throw InvalidInputException(message);
	}
	if (!TryCastToBigint(value, result)) {
		return false;
	}
	return result >= min && result <= max;
}

bool TryFirstCharacter(const string &value, string &result) {
	string message;
	if (value.empty() || !CheckUTF8(value, "value construction", message)) {
		return false;
	}
	auto lead = static_cast<uint8_t>(value[0]);
	idx_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
	result = value.substr(0, length);
	return true;
}

} // namespace HIVE_NAMESPACE
