/* ScummVM - Graphic Adventure Engine
 *
 * ScummVM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "alida/script_runtime.h"

namespace Alida {

namespace {

enum class TokenKind {
	Word,
	Number,
	String,
	Symbol,
	Newline
};

struct Token {
	TokenKind kind;
	Common::String value;
	uint offset;
};

using Tokens = Common::Array<Token>;

bool isDigit(byte c) {
	return c >= '0' && c <= '9';
}

bool isWordStart(byte c) {
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c >= 128;
}

bool isLineEnd(byte c) {
	return c == '\r' || c == '\n';
}

bool tokenize(const Common::String &source, uint start, uint end, Tokens &tokens, uint &errorOffset) {
	uint pos = start;
	bool inComment = false;
	while (pos < end) {
		const uint offset = pos;
		const byte c = source[pos++];
		const byte next = pos < end ? source[pos] : 0;

		if (isLineEnd(c)) {
			if (c == '\r' && next == '\n')
				++pos;
			tokens.push_back({TokenKind::Newline, Common::String(), offset});
			continue;
		}

		if (inComment) {
			if (c == '*' && next == '/') {
				inComment = false;
				++pos;
			}
			continue;
		}
		if (c == '/' && next == '*') {
			inComment = true;
			++pos;
			continue;
		}
		if ((c == '-' && next == '-') || c == '#') {
			while (pos < end && !isLineEnd(source[pos]))
				++pos;
			continue;
		}
		if (c == ' ' || c == '\t')
			continue;
		if (c == '\\') {
			uint tail = pos;
			while (tail < end && (source[tail] == ' ' || source[tail] == '\t'))
				++tail;
			if (tail < end && isLineEnd(source[tail])) {
				pos = tail + 1;
				if (source[tail] == '\r' && pos < end && source[pos] == '\n')
					++pos;
				continue;
			}
		}

		if (c == '"') {
			const uint first = pos;
			while (pos < end && source[pos] != '"' && !isLineEnd(source[pos]))
				++pos;
			if (pos == end || source[pos] != '"') {
				errorOffset = offset;
				return false;
			}
			tokens.push_back({TokenKind::String, Common::String(source.c_str() + first, pos - first), offset});
			++pos;
			continue;
		}

		if (isWordStart(c)) {
			while (pos < end && (isWordStart(source[pos]) || isDigit(source[pos])))
				++pos;
			tokens.push_back({TokenKind::Word, Common::String(source.c_str() + offset, pos - offset), offset});
			continue;
		}

		if (isDigit(c) || (c == '.' && isDigit(next))) {
			bool decimal = c == '.';
			while (pos < end) {
				if (!decimal && source[pos] == '.')
					decimal = true;
				else if (!isDigit(source[pos]))
					break;
				++pos;
			}
			tokens.push_back({TokenKind::Number, Common::String(source.c_str() + offset, pos - offset), offset});
			continue;
		}

		if (c == ';') {
			tokens.push_back({TokenKind::Newline, Common::String(), offset});
			continue;
		}
		if ((c == '&' && next == '&') || (c == '<' && (next == '=' || next == '>')) ||
		    (c == '>' && next == '='))
			++pos;
		tokens.push_back({TokenKind::Symbol, Common::String(source.c_str() + offset, pos - offset), offset});
	}

	errorOffset = end;
	return !inComment;
}

bool isToken(const Token &token, const char *name) {
	return (token.kind == TokenKind::Word || token.kind == TokenKind::Symbol) && token.value.equalsIgnoreCase(name);
}

uint findToken(const Tokens &tokens, uint first, uint end, const char *name) {
	uint depth = 0;
	for (uint i = first; i < end; ++i) {
		if (!depth && isToken(tokens[i], name))
			return i;
		if (isToken(tokens[i], "("))
			++depth;
		if (depth && isToken(tokens[i], ")"))
			--depth;
	}
	return end;
}

bool asNumber(const Common::String &text, double &value) {
	if (text.empty())
		return false;
	char *end;
	value = strtod(text.c_str(), &end);
	return end == text.c_str() + text.size() && value >= -1.0e100 && value <= 1.0e100;
}

Common::String boolString(bool value) {
	return value ? "true" : "false";
}

struct BinaryOperator {
	const char *symbol;
	uint precedence;
};

const BinaryOperator kOperators[] = {
	{"or", 1}, {"and", 2},
	{"is", 3}, {"=", 3}, {"<>", 3}, {"<", 3}, {">", 3}, {"<=", 3}, {">=", 3},
	{"&", 4}, {"&&", 4}, {"+", 5}, {"-", 5}, {"*", 6}, {"/", 6}
};

uint findOperator(const Tokens &tokens, uint first, uint end, uint level) {
	uint depth = 0;
	uint found = end;
	for (uint i = first; i < end; ++i) {
		const Token &token = tokens[i];
		if (isToken(token, "(")) {
			++depth;
			continue;
		}
		if (isToken(token, ")")) {
			if (depth)
				--depth;
			continue;
		}
		if (depth || i == first || (i == first + 1 && isToken(tokens[first], "there") && isToken(token, "is")))
			continue;

		for (const BinaryOperator &op : kOperators) {
			if (op.precedence != level || !isToken(token, op.symbol))
				continue;
			if ((isToken(token, "-") || isToken(token, "+")) && tokens[i - 1].kind == TokenKind::Symbol &&
			    !isToken(tokens[i - 1], ")"))
				break;
			found = i;
			break;
		}
	}
	return found;
}

bool applyBinary(const Token &op, const Common::String &a, const Common::String &b, bool negate,
                 Common::String &out) {
	const Common::String &name = op.value;
	if (name == "&" || name == "&&") {
		out = a + (name == "&&" ? " " : "") + b;
		return true;
	}
	if (isToken(op, "and") || isToken(op, "or")) {
		if (!b.equalsIgnoreCase("true") && !b.equalsIgnoreCase("false"))
			return false;
		out = boolString(b.equalsIgnoreCase("true"));
		return true;
	}

	double x = 0, y = 0;
	const bool aIsNumber = asNumber(a, x);
	const bool bIsNumber = asNumber(b, y);
	const bool numeric = aIsNumber && bIsNumber;
	if (isToken(op, "is") || name == "=" || name == "<>") {
		const bool equal = numeric ? x == y : a.equalsIgnoreCase(b);
		out = boolString((name == "<>" || negate) ? !equal : equal);
		return true;
	}
	if (name == "<" || name == ">" || name == "<=" || name == ">=") {
		const int order = numeric ? ((x > y) - (x < y)) : a.compareToIgnoreCase(b);
		out = boolString(name == "<" ? order < 0 : name == ">" ? order > 0 :
		                 name == "<=" ? order <= 0 : order >= 0);
		return true;
	}

	// Arithmetic treats an empty operand as zero.
	if ((!aIsNumber && !a.empty()) || (!bIsNumber && !b.empty()) || (name == "/" && y == 0))
		return false;
	const double value = name == "+" ? x + y : name == "-" ? x - y : name == "*" ? x * y : x / y;
	if (value < -1.0e100 || value > 1.0e100)
		return false;
	out = Common::String::format("%.15g", value);
	return true;
}

bool convertBase(const Common::Array<Common::String> &args, Common::String &out) {
	double from, to;
	if (args.size() != 3 || !asNumber(args[1], from) || !asNumber(args[2], to) ||
	    from < 2 || from > 36 || to < 2 || to > 36 || from != (uint)from || to != (uint)to)
		return false;

	static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
	const Common::String &text = args[0];
	const bool minus = text.hasPrefix("-");
	uint pos = minus || text.hasPrefix("+") ? 1 : 0;
	if (pos == text.size())
		return false;

	uint64 number = 0;
	const uint fromBase = from;
	const uint toBase = to;
	for (; pos < text.size(); ++pos) {
		const byte c = text[pos];
		uint digit = 36;
		if (c >= '0' && c <= '9')
			digit = c - '0';
		else if (c >= 'A' && c <= 'Z')
			digit = c - 'A' + 10;
		else if (c >= 'a' && c <= 'z')
			digit = c - 'a' + 10;
		if (digit >= fromBase || number > (~uint64(0) - digit) / fromBase)
			return false;
		number = number * fromBase + digit;
	}

	char buffer[66];
	uint offset = ARRAYSIZE(buffer);
	do {
		buffer[--offset] = digits[number % toBase];
		number /= toBase;
	} while (number);
	if (minus && buffer[offset] != '0')
		buffer[--offset] = '-';
	out = Common::String(buffer + offset, ARRAYSIZE(buffer) - offset);
	return true;
}

struct Argument {
	uint first;
	uint end;
};

} // namespace

class ScriptRuntime::Invocation {
public:
	Invocation(ScriptRuntime &runtime, const Common::Array<uint> &path, uint pathIndex,
	           const Handler &handler, ScriptError &error, uint depth, Common::String *returnValue)
		: _runtime(runtime), _path(path), _pathIndex(pathIndex), _script(*runtime._scripts[path[pathIndex]]),
		  _handler(handler), _error(error), _depth(depth), _returnValue(returnValue) {}

	enum class Flow { Continue, Stop, Pass, Error };

	Flow run(const Common::Array<Common::String> &arguments);

private:
	struct TextRange {
		Common::String text;
		Common::String variable;
		Common::String property;
		uint begin = 0;
		uint end = 0;
	};

	enum class BlockKind { If, Switch, Repeat };

	struct Block {
		BlockKind kind;
		bool outer;
		bool active;
		bool matched;
		bool last = false;
		bool broken = false;
		Common::String value;
		Common::String variable;
		uint body = 0;
		uint remaining = 0;
		uint conditionStart = 0;
		uint conditionEnd = 0;
		bool repeatWhileTrue = false;
		double counter = 0;
		double limit = 0;
		double increment = 0;

		Block(BlockKind type, bool parentActive, bool branchActive)
			: kind(type), outer(parentActive), active(branchActive), matched(branchActive) {}
	};

	bool isActive() const { return _blocks.empty() || _blocks.back().active; }

	bool fail(const char *text, uint offset);
	bool evaluate(uint first, uint end, Common::String &value, uint depth = 0);
	bool function(uint first, uint end, Common::String &value, uint depth);
	bool binaryDecode(const Common::Array<Argument> &arguments, Common::String &value, uint depth);
	bool textRange(uint first, uint end, TextRange &result, uint depth, bool writing);
	bool replaceText(const TextRange &target, uint begin, uint end, const Common::String &value);
	bool existenceExpression(uint first, uint end, Common::String &value, uint depth);
	uint lastItem(uint begin, uint end) const;
	bool reference(uint first, uint end, Common::String &value) const;
	bool condition(uint first, uint end, bool &value);
	Flow line(uint first, uint end);
	Flow repeat(uint first, uint end);
	Flow endRepeat(uint first);
	Flow statement(uint first, uint end);
	Common::String valueOf(const Common::String &name) const;
	bool assign(const Common::String &name, const Common::String &value);

	ScriptRuntime &_runtime;
	const Common::Array<uint> &_path;
	uint _pathIndex;
	const Script &_script;
	const Handler &_handler;
	ScriptError &_error;
	uint _depth;
	Common::String *_returnValue;
	Tokens _tokens;
	Variables _local;
	Variables _constants;
	Variables _globalNames;
	Common::String _commandResult;
	Common::Array<Block> _blocks;
	uint _resume = 0;
};

bool ScriptRuntime::Invocation::fail(const char *text, uint offset) {
	if (!_error.message.empty())
		return false;
	_error.message = text;
	_error.handler = _handler.name;
	_error.script = _path[_pathIndex];
	_error.line = 1;
	for (uint i = 0; i < offset; ++i) {
		if (_script.source[i] == '\r' ||
		    (_script.source[i] == '\n' && (i == 0 || _script.source[i - 1] != '\r')))
			++_error.line;
	}
	return false;
}

bool ScriptRuntime::Invocation::reference(uint first, uint end, Common::String &value) const {
	if (first == end)
		return false;
	const Token &last = _tokens[end - 1];
	uint start = _tokens[first].offset;
	const uint finish = last.offset + last.value.size() + (last.kind == TokenKind::String ? 2 : 0);
	value.clear();
	for (uint i = first; i + 1 < end; ++i) {
		const Token &kind = _tokens[i];
		if (!isToken(kind, "image") && !isToken(kind, "button") && !isToken(kind, "player") &&
		    !isToken(kind, "graphic") && !isToken(kind, "field") && !isToken(kind, "group") &&
		    !isToken(kind, "card") && !isToken(kind, "stack"))
			continue;
		const uint index = i + (isToken(_tokens[i + 1], "id") ? 2 : 1);
		if (index >= end || _tokens[index].kind != TokenKind::Word)
			continue;

		const Token &key = _tokens[index];
		if (!_local.contains(key.value) && !_globalNames.contains(key.value) && !_constants.contains(key.value))
			continue;
		const Common::String evaluated = valueOf(key.value);
		if (evaluated.contains('"') || evaluated.contains('\n') || evaluated.contains('\r'))
			return false;
		value += _script.source.substr(start, key.offset - start);
		value += '"' + evaluated + '"';
		start = key.offset + key.value.size();
		i = index;
	}
	value += _script.source.substr(start, finish - start);
	return true;
}

Common::String ScriptRuntime::Invocation::valueOf(const Common::String &name) const {
	if (_constants.contains(name))
		return _constants[name];
	if (_globalNames.contains(name))
		return _runtime.global(name);
	if (_local.contains(name))
		return _local[name];
	if (name.equalsIgnoreCase("empty") || name.equalsIgnoreCase("it"))
		return "";
	if (name.equalsIgnoreCase("space"))
		return " ";
	if (name.equalsIgnoreCase("return") || name.equalsIgnoreCase("cr"))
		return "\n";
	if (name.equalsIgnoreCase("tab"))
		return "\t";
	return name;
}

bool ScriptRuntime::Invocation::assign(const Common::String &name, const Common::String &value) {
	if (_constants.contains(name))
		return false;
	if (_globalNames.contains(name))
		_runtime._globals[name] = value;
	else
		_local[name] = value;
	return true;
}

bool ScriptRuntime::Invocation::existenceExpression(uint first, uint end, Common::String &value, uint depth) {
	uint kind = first + 2;
	const bool invert = kind < end && isToken(_tokens[kind], "not");
	if (invert)
		++kind;
	if (kind < end && (isToken(_tokens[kind], "a") || isToken(_tokens[kind], "an")))
		++kind;
	if (kind + 1 >= end)
		return false;

	bool exists;
	const bool directory = isToken(_tokens[kind], "folder") || isToken(_tokens[kind], "directory");
	if (directory || isToken(_tokens[kind], "file")) {
		Common::String path;
		if (!evaluate(kind + 1, end, path, depth + 1) || !_runtime._host.pathExists(path, directory, exists))
			return false;
	} else {
		Common::String object, result;
		if (!reference(kind, end, object) || !_runtime._host.callFunction(_path[_pathIndex], "exists", {object}, result))
			return false;
		exists = result.equalsIgnoreCase("true");
	}
	value = boolString(invert ? !exists : exists);
	return true;
}

uint ScriptRuntime::Invocation::lastItem(uint begin, uint end) const {
	if (begin < end && isToken(_tokens[begin], "the"))
		++begin;
	if (begin + 3 < end && isToken(_tokens[begin], "last") && isToken(_tokens[begin + 1], "item") &&
	    isToken(_tokens[begin + 2], "of"))
		return begin + 3;
	return end;
}

bool ScriptRuntime::Invocation::textRange(uint first, uint end, TextRange &result, uint depth, bool writing) {
	if (first == end || depth >= 64)
		return false;

	uint kind = first;
	if (isToken(_tokens[kind], "the"))
		++kind;
	if (kind < end && (isToken(_tokens[kind], "char") || isToken(_tokens[kind], "character") ||
	    isToken(_tokens[kind], "line") || isToken(_tokens[kind], "item") || isToken(_tokens[kind], "word"))) {
		const uint of = findToken(_tokens, kind + 1, end, "of");
		const uint to = findToken(_tokens, kind + 1, of, "to");
		Common::String firstNumber, lastNumber;
		double beginIndex, endIndex;
		if (of == end || !evaluate(kind + 1, to, firstNumber, depth + 1) ||
		    !asNumber(firstNumber, beginIndex) || beginIndex < 1 || beginIndex > 65536 ||
		    beginIndex != (uint)beginIndex)
			return false;
		endIndex = beginIndex;
		if (to != of && (!evaluate(to + 1, of, lastNumber, depth + 1) ||
		    !asNumber(lastNumber, endIndex) || endIndex < beginIndex || endIndex > 65536 ||
		    endIndex != (uint)endIndex))
			return false;
		if (!textRange(of + 1, end, result, depth + 1, writing))
			return false;

		if (isToken(_tokens[kind], "line") || isToken(_tokens[kind], "item")) {
			const char delimiter = isToken(_tokens[kind], "line") ? '\n' : _runtime._itemDelimiter[0];
			uint start = result.begin;
			uint index = 1;
			for (; index < (uint)beginIndex; ++index) {
				const size_t separator = result.text.find(delimiter, start);
				if (separator == Common::String::npos || separator >= result.end)
					break;
				start = separator + 1;
			}
			if (index < (uint)beginIndex) {
				if (!writing) {
					result.begin = result.end;
					return true;
				}
				Common::String padding;
				for (; index < (uint)beginIndex; ++index)
					padding += delimiter;
				result.text = result.text.substr(0, result.end) + padding + result.text.substr(result.end);
				result.end += padding.size();
				start = result.end;
			}
			uint finish = start;
			for (; index <= (uint)endIndex; ++index) {
				const size_t separator = result.text.find(delimiter, finish);
				if (separator == Common::String::npos || separator >= result.end) {
					finish = result.end;
					break;
				}
				finish = separator + (index < (uint)endIndex ? 1 : 0);
			}
			result.begin = start;
			result.end = finish;
			return true;
		}

		if (isToken(_tokens[kind], "word")) {
			const auto whitespace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
			uint pos = result.begin;
			uint start = result.end;
			uint finish = result.end;
			for (uint word = 1; pos < result.end && word <= (uint)endIndex; ++word) {
				while (pos < result.end && whitespace(result.text[pos]))
					++pos;
				if (word == (uint)beginIndex)
					start = pos;
				while (pos < result.end && !whitespace(result.text[pos]))
					++pos;
				finish = pos;
			}
			result.begin = start;
			result.end = MAX(start, finish);
			return true;
		}

		const uint base = result.begin;
		result.begin = MIN(result.end, base + (uint)beginIndex - 1);
		result.end = MIN(result.end, base + (uint)endIndex);
		return true;
	}

	if (end == first + 1 && _tokens[first].kind == TokenKind::Word) {
		result.variable = _tokens[first].value;
		result.text = valueOf(result.variable);
	} else if (isToken(_tokens[first], "button") || isToken(_tokens[first], "field")) {
		Common::String name;
		if (!reference(first, end, name))
			return false;
		result.property = "text of " + name;
		if (!_runtime._host.getProperty(_path[_pathIndex], result.property, result.text))
			return false;
	} else if (writing || !evaluate(first, end, result.text, depth + 1)) {
		return false;
	}
	result.end = result.text.size();
	return true;
}

bool ScriptRuntime::Invocation::replaceText(const TextRange &target, uint begin, uint end, const Common::String &value) {
	const Common::String text = target.text.substr(0, begin) + value + target.text.substr(end);
	if (!target.variable.empty()) {
		return assign(target.variable, text);
	}
	return !target.property.empty() && _runtime._host.setProperty(_path[_pathIndex], target.property, text);
}

bool ScriptRuntime::Invocation::binaryDecode(const Common::Array<Argument> &arguments, Common::String &value, uint depth) {
	static const char digits[] = "0123456789abcdef";
	Common::String format, data;
	if (arguments.size() < 3 || !evaluate(arguments[0].first, arguments[0].end, format, depth + 1) ||
	    !evaluate(arguments[1].first, arguments[1].end, data, depth + 1))
		return false;

	Common::Array<Common::String> values;
	uint offset = 0;
	for (uint pos = 0; pos < format.size();) {
		const byte code = format[pos++];
		if (code != 'H' && code != 'h')
			return false;

		const uint first = pos;
		uint count = 0;
		while (pos < format.size() && isDigit(format[pos])) {
			if (count > 104857)
				return false;
			count = count * 10 + format[pos++] - '0';
		}
		if (pos == first)
			count = 1;

		const uint bytes = (count + 1) / 2;
		if (bytes > data.size() - offset)
			break;

		Common::String formatValue;
		for (uint n = 0; n < count; ++n) {
			const byte c = data[offset + n / 2];
			const bool high = ((n % 2) == 0) == (code == 'H');
			formatValue += digits[(high ? c >> 4 : c) & 0x0f];
		}
		offset += bytes;
		values.push_back(formatValue);
	}

	if (values.size() > arguments.size() - 2)
		return false;
	for (uint n = 2; n < values.size() + 2; ++n) {
		const Argument &destination = arguments[n];
		if (destination.first + 1 != destination.end || _tokens[destination.first].kind != TokenKind::Word)
			return false;
		const Common::String &name = _tokens[destination.first].value;
		if (_constants.contains(name) || (!_local.contains(name) && !_globalNames.contains(name)))
			return false;
	}
	for (uint n = 0; n < values.size(); ++n)
		assign(_tokens[arguments[n + 2].first].value, values[n]);
	value = Common::String::format("%u", values.size());
	return true;
}

bool ScriptRuntime::Invocation::function(uint first, uint end, Common::String &value, uint depth) {
	const Common::String &name = _tokens[first].value;
	Common::Array<Argument> arguments;
	uint arg = first + 2;
	while (arg < end - 1) {
		const uint comma = findToken(_tokens, arg, end - 1, ",");
		if (arg == comma || (comma + 1 == end - 1))
			return false;
		arguments.push_back({arg, comma});
		arg = comma + 1;
	}

	if (name.equalsIgnoreCase("binaryDecode"))
		return binaryDecode(arguments, value, depth);

	if (name.equalsIgnoreCase("exists") && arguments.size() == 1) {
		Common::String object;
		return reference(arguments[0].first, arguments[0].end, object) &&
		       _runtime._host.callFunction(_path[_pathIndex], name, {object}, value);
	}
	Common::Array<Common::String> values;
	for (const Argument &argument : arguments) {
		Common::String evaluated;
		if (!evaluate(argument.first, argument.end, evaluated, depth + 1))
			return false;
		values.push_back(evaluated);
	}

	if (name.equalsIgnoreCase("abs") && values.size() == 1) {
		double number;
		if (!asNumber(values[0], number))
			return false;
		value = Common::String::format("%.15g", number == 0 ? 0.0 : ABS(number));
		return true;
	}
	if (name.equalsIgnoreCase("baseConvert"))
		return convertBase(values, value);
	const MessageResult nested = _runtime.dispatch(_path, _pathIndex, name, values, _error, _depth + 1, &value);
	if (nested != MessageResult::Unhandled)
		return nested == MessageResult::Handled;
	return _runtime._host.callFunction(_path[_pathIndex], name, values, value);
}

bool ScriptRuntime::Invocation::evaluate(uint first, uint end, Common::String &value, uint depth) {
	if (first == end || depth >= 64)
		return false;

	for (uint level = 1; level <= 6; ++level) {
		const uint i = findOperator(_tokens, first, end, level);
		if (i == end)
			continue;

		Common::String a, b;
		if (!evaluate(first, i, a, depth + 1))
			return false;

		const Token &op = _tokens[i];
		if (isToken(op, "or") || isToken(op, "and")) {
			if (!a.equalsIgnoreCase("false") && !a.equalsIgnoreCase("true"))
				return false;
			if ((isToken(op, "or") && a.equalsIgnoreCase("true")) ||
			    (isToken(op, "and") && a.equalsIgnoreCase("false"))) {
				value = a;
				return true;
			}
		}

		const bool negate = isToken(op, "is") && i + 1 < end && isToken(_tokens[i + 1], "not");
		return evaluate(i + (negate ? 2 : 1), end, b, depth + 1) && applyBinary(op, a, b, negate, value);
	}

	const Token &token = _tokens[first];
	if (end == first + 1) {
		if (token.kind == TokenKind::Symbol)
			return false;
		value = token.kind == TokenKind::Word ? valueOf(token.value) : token.value;
		return true;
	}
	if (isToken(token, "(") && isToken(_tokens[end - 1], ")"))
		return evaluate(first + 1, end - 1, value, depth + 1);
	if (isToken(token, "-") || isToken(token, "+") || isToken(token, "not")) {
		Common::String operand;
		if (!evaluate(first + 1, end, operand, depth + 1))
			return false;
		if (isToken(token, "not")) {
			if (!operand.equalsIgnoreCase("true") && !operand.equalsIgnoreCase("false"))
				return false;
			value = boolString(operand.equalsIgnoreCase("false"));
			return true;
		}
		double number = 0;
		if (!operand.empty() && !asNumber(operand, number))
			return false;
		value = Common::String::format("%.15g", token.value == "-" ? -number : number);
		return true;
	}
	if (token.kind == TokenKind::Word && isToken(_tokens[first + 1], "(") && isToken(_tokens[end - 1], ")"))
		return function(first, end, value, depth);

	if (end == first + 2 && isToken(token, "the") && isToken(_tokens[first + 1], "result")) {
		value = _commandResult;
		return true;
	}
	if (end == first + 2 && isToken(token, "the") && isToken(_tokens[first + 1], "itemDelimiter")) {
		value = _runtime._itemDelimiter;
		return true;
	}

	const uint container = lastItem(first, end);
	if (container != end) {
		Common::String items;
		if (!evaluate(container, end, items, depth + 1))
			return false;
		const size_t split = items.findLastOf(_runtime._itemDelimiter[0]);
		value = split == Common::String::npos ? items : items.substr(split + 1);
		return true;
	}
	if (isToken(token, "the") && first + 5 < end && isToken(_tokens[first + 1], "number") &&
	    isToken(_tokens[first + 2], "of") && isToken(_tokens[first + 3], "lines") &&
	    isToken(_tokens[first + 4], "of")) {
		Common::String text;
		if (!evaluate(first + 5, end, text, depth + 1))
			return false;
		uint lines = text.empty() ? 0 : 1;
		for (uint i = 0; i + 1 < text.size(); ++i) {
			if (text[i] == '\n')
				++lines;
		}
		value = Common::String::format("%u", lines);
		return true;
	}

	if (isToken(token, "item")) {
		const uint of = findToken(_tokens, first + 1, end, "of");
		Common::String number, items;
		double index;
		if (of == end || !evaluate(first + 1, of, number, depth + 1) ||
		    !asNumber(number, index) || index < 0 || index > 1048576 ||
		    index != (uint)index || !evaluate(of + 1, end, items, depth + 1))
			return false;
		if (index == 0) {
			value.clear();
			return true;
		}
		uint start = 0;
		const char delimiter = _runtime._itemDelimiter[0];
		for (uint i = 1; i < (uint)index; ++i) {
			const auto split = items.find(delimiter, start);
			if (split == Common::String::npos) {
				value.clear();
				return true;
			}
			start = split + 1;
		}
		const auto finish = items.find(delimiter, start);
		value = items.substr(start, finish == Common::String::npos ? finish : finish - start);
		return true;
	}

	if (isToken(token, "there") && isToken(_tokens[first + 1], "is"))
		return existenceExpression(first, end, value, depth);

	const uint chunk = isToken(token, "the") ? first + 1 : first;
	if (isToken(_tokens[chunk], "char") || isToken(_tokens[chunk], "character") ||
	    isToken(_tokens[chunk], "line") || isToken(_tokens[chunk], "word") ||
	    isToken(_tokens[chunk], "button") || isToken(_tokens[chunk], "field")) {
		TextRange target;
		if (!textRange(first, end, target, depth + 1, false))
			return false;
		value = target.text.substr(target.begin, target.end - target.begin);
		return true;
	}

	if (isToken(token, "the")) {
		Common::String name;
		if (!reference(first + 1, end, name))
			return false;
		if (name.equalsIgnoreCase("itemDelimiter")) {
			value = _runtime._itemDelimiter;
			return true;
		}
		return _runtime._host.getProperty(_path[_pathIndex], name, value);
	}
	return false;
}

bool ScriptRuntime::Invocation::condition(uint first, uint end, bool &value) {
	Common::String text;
	if (!evaluate(first, end, text) || (!text.equalsIgnoreCase("true") && !text.equalsIgnoreCase("false")))
		return false;
	value = text.equalsIgnoreCase("true");
	return true;
}

ScriptRuntime::Invocation::Flow ScriptRuntime::Invocation::repeat(uint first, uint end) {
	Block block(BlockKind::Repeat, isActive(), isActive());
	block.body = end + 1;
	if (first + 1 < end && block.active &&
	    (isToken(_tokens[first + 1], "while") || isToken(_tokens[first + 1], "until"))) {
		block.conditionStart = first + 2;
		block.conditionEnd = end;
		block.repeatWhileTrue = isToken(_tokens[first + 1], "while");
		bool selected;
		if (!condition(block.conditionStart, block.conditionEnd, selected)) {
			fail("Unsupported repeat condition", _tokens[first].offset);
			return Flow::Error;
		}
		block.active = selected == block.repeatWhileTrue;
		_blocks.push_back(block);
		return Flow::Continue;
	}
	if (first + 1 < end && block.active && isToken(_tokens[end - 1], "times")) {
		uint countStart = first + 1;
		if (isToken(_tokens[countStart], "for"))
			++countStart;
		Common::String value;
		double count;
		if (countStart >= end - 1 || !evaluate(countStart, end - 1, value) ||
		    !asNumber(value, count) || count < -1000000 || count > 1000000 || count != (int)count) {
			fail("Unsupported repeat count", _tokens[first].offset);
			return Flow::Error;
		}
		block.active = count > 0;
		block.remaining = block.active ? (uint)count : 0;
		_blocks.push_back(block);
		return Flow::Continue;
	}
	if (first + 1 < end && block.active) {
		const uint to = findToken(_tokens, first + 4, end, "to");
		const uint step = findToken(_tokens, to + 1, end, "step");
		const bool descending = to < end && to > first + 4 && isToken(_tokens[to - 1], "down");
		const uint startEnd = descending ? to - 1 : to;
		Common::String a, b, delta;
		block.increment = descending ? -1 : 1;
		if (first + 5 >= end || !isToken(_tokens[first + 1], "with") ||
		    _tokens[first + 2].kind != TokenKind::Word || !isToken(_tokens[first + 3], "=") ||
		    to >= end || !evaluate(first + 4, startEnd, a) || !asNumber(a, block.counter) ||
		    !evaluate(to + 1, step, b) || !asNumber(b, block.limit) ||
		    (step != end && (!evaluate(step + 1, end, delta) || !asNumber(delta, block.increment))) ||
		    block.increment == 0) {
			fail("Unsupported repeat range", _tokens[first].offset);
			return Flow::Error;
		}
		// MetaCard scripts in Alida use positive step magnitudes with "down to".
		if (descending && block.increment > 0)
			block.increment = -block.increment;
		block.variable = _tokens[first + 2].value;
		block.active = block.increment > 0 ? block.counter <= block.limit : block.counter >= block.limit;
		if (block.active && !assign(block.variable, Common::String::format("%.15g", block.counter))) {
			fail("Cannot assign repeat counter", _tokens[first].offset);
			return Flow::Error;
		}
	}
	_blocks.push_back(block);
	return Flow::Continue;
}

ScriptRuntime::Invocation::Flow ScriptRuntime::Invocation::endRepeat(uint first) {
	if (_blocks.empty() || _blocks.back().kind != BlockKind::Repeat) {
		fail("Unexpected end repeat", _tokens[first].offset);
		return Flow::Error;
	}

	Block &block = _blocks.back();
	if (block.active && !block.broken) {
		if (block.conditionEnd) {
			bool selected;
			if (!condition(block.conditionStart, block.conditionEnd, selected)) {
				fail("Unsupported repeat condition", _tokens[block.conditionStart - 2].offset);
				return Flow::Error;
			}
			if (selected == block.repeatWhileTrue)
				_resume = block.body;
			else
				_blocks.pop_back();
			return Flow::Continue;
		}
		if (block.remaining) {
			if (--block.remaining)
				_resume = block.body;
			else
				_blocks.pop_back();
			return Flow::Continue;
		}
		if (block.variable.empty()) {
			_resume = block.body;
			return Flow::Continue;
		}
		const double next = block.counter + block.increment;
		if (next == block.counter) {
			fail("Repeat counter did not advance", _tokens[first].offset);
			return Flow::Error;
		}
		block.counter = next;
		if (block.increment > 0 ? next <= block.limit : next >= block.limit) {
			if (!assign(block.variable, Common::String::format("%.15g", next))) {
				fail("Cannot assign repeat counter", _tokens[first].offset);
				return Flow::Error;
			}
			_resume = block.body;
			return Flow::Continue;
		}
	}
	_blocks.pop_back();
	return Flow::Continue;
}

ScriptRuntime::Invocation::Flow ScriptRuntime::Invocation::line(uint first, uint end) {
	const Token &token = _tokens[first];
	const bool active = isActive();
	if (isToken(token, "repeat"))
		return repeat(first, end);
	if (isToken(token, "end") && first + 2 == end && isToken(_tokens[first + 1], "repeat"))
		return endRepeat(first);
	if (isToken(token, "if")) {
		const uint then = findToken(_tokens, first + 1, end, "then");
		bool selected = false;
		if (then == end || (active && !condition(first + 1, then, selected))) {
			fail("Expected an if condition followed by then", token.offset);
			return Flow::Error;
		}
		if (then + 1 == end) {
			_blocks.push_back(Block(BlockKind::If, active, selected));
			return Flow::Continue;
		}
		const uint otherwise = findToken(_tokens, then + 1, end, "else");
		uint elseFirst = otherwise + 1;
		uint elseEnd = end;
		if (otherwise == end) {
			uint next = end;
			while (next < _tokens.size() && _tokens[next].kind == TokenKind::Newline)
				++next;
			if (next + 1 < _tokens.size() && isToken(_tokens[next], "else") &&
			    _tokens[next + 1].kind != TokenKind::Newline && !isToken(_tokens[next + 1], "if")) {
				elseFirst = elseEnd = next + 1;
				while (elseEnd < _tokens.size() && _tokens[elseEnd].kind != TokenKind::Newline)
					++elseEnd;
				_resume = elseEnd + 1;
			}
		}
		if (!active)
			return Flow::Continue;
		if (selected)
			return statement(then + 1, otherwise);
		return elseFirst < elseEnd ? statement(elseFirst, elseEnd) : Flow::Continue;
	}

	if (isToken(token, "else")) {
		if (_blocks.empty() || _blocks.back().kind != BlockKind::If || _blocks.back().last) {
			fail("Unexpected else", token.offset);
			return Flow::Error;
		}
		Block &branch = _blocks.back();
		bool selected = branch.outer && !branch.broken && !branch.matched;
		const bool elseIf = first + 1 < end && isToken(_tokens[first + 1], "if");
		if (elseIf) {
			const uint then = findToken(_tokens, first + 2, end, "then");
			if (then + 1 != end || (selected && !condition(first + 2, then, selected))) {
				fail("Expected else if followed by then", token.offset);
				return Flow::Error;
			}
		}
		branch.last = !elseIf;
		branch.active = selected;
		branch.matched = branch.matched || selected;
		if (branch.last && first + 1 < end) {
			uint next = end;
			while (next < _tokens.size() && _tokens[next].kind == TokenKind::Newline)
				++next;
			// A single statement after else can also end a multiline branch.
			if (next + 1 >= _tokens.size() || !isToken(_tokens[next], "end") || !isToken(_tokens[next + 1], "if"))
				_blocks.pop_back();
			if (selected)
				return statement(first + 1, end);
		}
		return Flow::Continue;
	}

	if (isToken(token, "switch")) {
		Block selection(BlockKind::Switch, active, false);
		if (first + 1 == end)
			selection.value = "true";
		else if (active && !evaluate(first + 1, end, selection.value)) {
			fail("Unsupported switch expression", token.offset);
			return Flow::Error;
		}
		_blocks.push_back(selection);
		return Flow::Continue;
	}

	if (isToken(token, "case") || isToken(token, "default")) {
		if (_blocks.empty() || _blocks.back().kind != BlockKind::Switch || _blocks.back().last) {
			fail("Unexpected switch branch", token.offset);
			return Flow::Error;
		}
		Block &selection = _blocks.back();
		const bool isDefault = isToken(token, "default");
		selection.last = isDefault;
		if (!selection.outer || selection.broken)
			return Flow::Continue;

		if (!selection.matched) {
			Common::String value, equal;
			if (!isDefault && (!evaluate(first + 1, end, value) ||
			    !applyBinary({TokenKind::Symbol, "=", token.offset}, selection.value, value, false, equal))) {
				fail("Unsupported case expression", token.offset);
				return Flow::Error;
			}
			selection.active = selection.matched = isDefault || equal == "true";
		}
		return Flow::Continue;
	}

	if (isToken(token, "end") && first + 2 == end &&
	    (isToken(_tokens[first + 1], "if") || isToken(_tokens[first + 1], "switch"))) {
		const BlockKind kind = isToken(_tokens[first + 1], "if") ? BlockKind::If : BlockKind::Switch;
		if (_blocks.empty() || _blocks.back().kind != kind) {
			fail("Unexpected block terminator", token.offset);
			return Flow::Error;
		}
		_blocks.pop_back();
		return Flow::Continue;
	}

	return active ? statement(first, end) : Flow::Continue;
}

ScriptRuntime::Invocation::Flow ScriptRuntime::Invocation::statement(uint first, uint end) {
	const Token &command = _tokens[first];
	if (isToken(command, "constant")) {
		Common::String initial;
		if (first + 3 < end && _tokens[first + 1].kind == TokenKind::Word &&
		    isToken(_tokens[first + 2], "=") && !_constants.contains(_tokens[first + 1].value) &&
		    evaluate(first + 3, end, initial)) {
			_constants[_tokens[first + 1].value] = initial;
			return Flow::Continue;
		}
		fail("Unsupported constant declaration", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "global") || isToken(command, "local")) {
		for (uint i = first + 1; i < end; i += 2) {
			if (_tokens[i].kind != TokenKind::Word || (i + 1 < end &&
			    !isToken(_tokens[i + 1], ","))) {
				fail("Invalid variable declaration", command.offset);
				return Flow::Error;
			}
			if (isToken(command, "global"))
				_globalNames[_tokens[i].value] = "";
			else if (!_local.contains(_tokens[i].value))
				_local[_tokens[i].value] = "";
		}
		return Flow::Continue;
	}

	const bool exitBlock = isToken(command, "exit") && first + 2 == end;
	const bool exitRepeat = exitBlock && isToken(_tokens[first + 1], "repeat");
	const bool exitSwitch = exitBlock && isToken(_tokens[first + 1], "switch");
	if ((isToken(command, "break") && first + 1 == end) || exitRepeat || exitSwitch) {
		for (uint i = _blocks.size(); i > 0; --i) {
			Block &block = _blocks[i - 1];
			block.active = false;
			block.broken = true;
			if (block.kind == (exitRepeat ? BlockKind::Repeat : BlockKind::Switch))
				return Flow::Continue;
		}
		fail(exitRepeat ? "Exit outside repeat" : "Break outside switch", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "pass") && end == first + 2 &&
	    _tokens[first + 1].value.equalsIgnoreCase(_handler.name))
		return Flow::Pass;

	if (isToken(command, "return") && _returnValue) {
		if (end == first + 1) {
			_returnValue->clear();
			return Flow::Stop;
		}
		if (evaluate(first + 1, end, *_returnValue))
			return Flow::Stop;
		if (_error.message.empty())
			fail("Unsupported return expression", command.offset);
		return Flow::Error;
	}

	if ((isToken(command, "exit") && end == first + 2 &&
	     _tokens[first + 1].value.equalsIgnoreCase(_handler.name)) ||
	    (isToken(command, "return") && end == first + 1))
		return Flow::Stop;

	Common::String value;
	if (isToken(command, "get") && evaluate(first + 1, end, value)) {
		assign("it", value);
		return Flow::Continue;
	}

	if (isToken(command, "put")) {
		uint into = findToken(_tokens, first + 1, end, "into");
		uint before = findToken(_tokens, first + 1, end, "before");
		uint after = findToken(_tokens, first + 1, end, "after");
		const uint delimiter = MIN(into, MIN(before, after));
		const uint item = lastItem(delimiter + 1, end);
		const bool isItem = item < end;
		const bool variable = delimiter + 2 == end && _tokens[delimiter + 1].kind == TokenKind::Word;
		const bool hasValue = delimiter < end && evaluate(first + 1, delimiter, value);
		if (hasValue && (variable || (isItem && item + 1 == end && _tokens[item].kind == TokenKind::Word && delimiter == into))) {
			const Common::String &dest = _tokens[isItem ? item : delimiter + 1].value;
			if (isItem) {
				Common::String items = valueOf(dest);
				const size_t split = items.findLastOf(_runtime._itemDelimiter[0]);
				if (split != Common::String::npos)
					value = items.substr(0, split + 1) + value;
			} else if (delimiter == before) {
				value += valueOf(dest);
			} else if (delimiter == after) {
				value = valueOf(dest) + value;
			}
			if (assign(dest, value))
				return Flow::Continue;
		}
		if (hasValue) {
			TextRange target;
			if (textRange(delimiter + 1, end, target, 0, true)) {
				const uint begin = delimiter == after ? target.end : target.begin;
				const uint finish = delimiter == before ? target.begin : target.end;
				if (replaceText(target, begin, finish, value))
					return Flow::Continue;
			}
		}
		fail("Unsupported put expression or destination", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "delete")) {
		uint kind = first + 1;
		if (kind < end && isToken(_tokens[kind], "the"))
			++kind;
		if (kind + 3 < end && isToken(_tokens[kind], "last") &&
		    (isToken(_tokens[kind + 1], "char") || isToken(_tokens[kind + 1], "character")) &&
		    isToken(_tokens[kind + 2], "of")) {
			TextRange target;
			if (textRange(kind + 3, end, target, 0, true) &&
			    (target.begin == target.end || replaceText(target, target.end - 1, target.end, Common::String())))
				return Flow::Continue;
			fail("Unsupported character deletion destination", command.offset);
			return Flow::Error;
		}
		const uint item = lastItem(first + 1, end);
		if (item + 1 == end && _tokens[item].kind == TokenKind::Word) {
			const Common::String &name = _tokens[item].value;
			const Common::String items = valueOf(name);
			const size_t split = items.findLastOf(_runtime._itemDelimiter[0]);
			if (assign(name, split == Common::String::npos ? Common::String() : items.substr(0, split)))
				return Flow::Continue;
		}
		TextRange target;
		if (textRange(first + 1, end, target, 0, true) &&
		    replaceText(target, target.begin, target.end, Common::String()))
			return Flow::Continue;
		fail("Unsupported delete destination", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "set")) {
		const uint to = findToken(_tokens, first + 2, end, "to");
		Common::String name;
		if (to < end && isToken(_tokens[first + 1], "the") && reference(first + 2, to, name) &&
		    evaluate(to + 1, end, value)) {
			if (name.equalsIgnoreCase("itemDelimiter") && value.size() == 1) {
				_runtime._itemDelimiter = value;
				return Flow::Continue;
			}
			if (_runtime._host.setProperty(_path[_pathIndex], name, value))
				return Flow::Continue;
			fail(Common::String::format("Unsupported property %s", name.c_str()).c_str(), command.offset);
			return Flow::Error;
		}
		fail("Unsupported set expression", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "send")) {
		const uint to = findToken(_tokens, first + 1, end, "to");
		const uint in = findToken(_tokens, to + 1, end, "in");
		Common::String message, target, delay;
		double ticks = 0;
		uint32 pendingId = 0;
		if (to < end && evaluate(first + 1, to, message) && reference(to + 1, in, target) &&
		    (in == end || (evaluate(in + 1, end, delay) && asNumber(delay, ticks))) &&
		    ticks >= 0 && ticks <= 86400 * 60 &&
		    _runtime._host.sendMessage(_path[_pathIndex], target, message, (uint)ticks, pendingId)) {
			_commandResult = pendingId ? Common::String::format("%u", pendingId) : Common::String();
			return Flow::Continue;
		}
		fail("Unsupported send target or message", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "wait")) {
		if (first + 1 < end && isToken(_tokens[first + 1], "until")) {
			Common::String expression;
			reference(first + 2, end, expression);
			for (;;) {
				if (_runtime._host.bypassWaitUntil(expression))
					return Flow::Continue;
				bool selected;
				if (!condition(first + 2, end, selected))
					break;
				if (selected)
					return Flow::Continue;
				if (!_runtime._host.waitTicks(1))
					break;
			}
		} else {
			Common::String duration;
			double ticks;
			if (evaluate(first + 1, end, duration) && asNumber(duration, ticks) &&
			    ticks >= 0 && ticks <= 86400 * 60 && _runtime._host.waitTicks((uint)ticks))
				return Flow::Continue;
		}
		fail("Could not complete wait", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "unlock") && first + 2 < end && isToken(_tokens[first + 1], "screen") &&
	    isToken(_tokens[first + 2], "with")) {
		Common::String effect;
		if (reference(first + 3, end, effect) &&
		    _runtime._host.runCommand(_path[_pathIndex], "unlock", {"screen", effect}))
			return Flow::Continue;
		fail("Unsupported screen effect", command.offset);
		return Flow::Error;
	}

	if ((isToken(command, "show") || isToken(command, "hide") || isToken(command, "stop") || isToken(command, "start") || isToken(command, "go") ||
	    (isToken(command, "close") && !isToken(_tokens[MIN(first + 1, end - 1)], "file"))) &&
	    first + 1 < end) {
		const uint at = isToken(command, "show") ? findToken(_tokens, first + 1, end, "at") : end;
		Common::String target;
		if (reference(first + 1, at, target)) {
			bool located = true;
			if (at < end) {
				const uint comma = findToken(_tokens, at + 1, end, ",");
				Common::String x, y;
				located = comma < end && evaluate(at + 1, comma, x) && evaluate(comma + 1, end, y) &&
				          _runtime._host.setProperty(_path[_pathIndex], "loc of " + target, x + "," + y);
			}
			if (located && _runtime._host.runCommand(_path[_pathIndex], command.value, {target}))
				return Flow::Continue;
		}
		fail(Common::String::format("Unsupported control for %s", command.value.c_str()).c_str(), command.offset);
		return Flow::Error;
	}

	if ((isToken(command, "open") || isToken(command, "close")) &&
	    first + 2 < end && isToken(_tokens[first + 1], "file")) {
		const bool open = isToken(command, "open");
		const bool write = open && end >= first + 5 && isToken(_tokens[end - 2], "for") && isToken(_tokens[end - 1], "write");
		Common::String path;
		if (evaluate(first + 2, write ? end - 2 : end, path) && _runtime._host.openFile(path, open, write))
			return Flow::Continue;
		fail("Could not change MetaCard file state", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "ask") && first + 2 < end && isToken(_tokens[first + 1], "file")) {
		Common::String prompt;
		if (evaluate(first + 2, end, prompt) && _runtime._host.askFile(prompt, value)) {
			assign("it", value);
			return Flow::Continue;
		}
		fail("Could not choose a MetaCard file", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "write")) {
		const uint to = findToken(_tokens, first + 1, end, "to");
		Common::String path;
		if (to + 2 < end && isToken(_tokens[to + 1], "file") &&
		    evaluate(first + 1, to, value) && evaluate(to + 2, end, path) && _runtime._host.writeFile(path, value))
			return Flow::Continue;
		fail("Could not write MetaCard file", command.offset);
		return Flow::Error;
	}

	if (isToken(command, "read") && first + 4 < end &&
	    isToken(_tokens[first + 1], "from") && isToken(_tokens[first + 2], "file")) {
		const uint count = findToken(_tokens, first + 3, end, "for");
		const Token &unit = _tokens[end - 1];
		const bool lines = isToken(unit, "line") || isToken(unit, "lines");
		const bool characters = isToken(unit, "char") || isToken(unit, "chars") ||
		                        isToken(unit, "character") || isToken(unit, "characters");
		Common::String path, length;
		double amount;
		if (count + 2 < end && (lines || characters) &&
		    evaluate(first + 3, count, path) && evaluate(count + 1, end - 1, length) &&
		    asNumber(length, amount) && amount >= 0 && amount <= 1048576 && amount == (uint)amount) {
			const bool read = lines ? _runtime._host.readFileLines(path, (uint)amount, value) :
			                          _runtime._host.readFile(path, (uint)amount, value);
			if (read) {
				assign("it", value);
				return Flow::Continue;
			}
		}
		fail("Could not read MetaCard file", command.offset);
		return Flow::Error;
	}

	if (command.kind != TokenKind::Word) {
		fail("Expected a command name", command.offset);
		return Flow::Error;
	}

	Common::Array<Common::String> arguments;
	uint arg = first + 1;
	while (arg < end) {
		const uint comma = findToken(_tokens, arg, end, ",");
		if (!evaluate(arg, comma, value)) {
			fail(Common::String::format("Unsupported arguments for %s", command.value.c_str()).c_str(), command.offset);
			return Flow::Error;
		}
		arguments.push_back(value);
		arg = comma + 1;
	}

	const MessageResult nested = _runtime.dispatch(_path, _pathIndex, command.value, arguments, _error, _depth + 1);
	if (nested == MessageResult::Failed)
		return Flow::Error;
	if (nested == MessageResult::Handled ||
	    _runtime._host.runCommand(_path[_pathIndex], command.value, arguments))
		return Flow::Continue;

	fail(Common::String::format("Unsupported command %s", command.value.c_str()).c_str(), command.offset);
	return Flow::Error;
}

ScriptRuntime::Invocation::Flow ScriptRuntime::Invocation::run(const Common::Array<Common::String> &arguments) {
	Tokens declaration;
	uint offset;
	if (!tokenize(_script.source, _handler.declaration, _handler.body, declaration, offset) ||
	    !tokenize(_script.source, _handler.body, _handler.end, _tokens, offset)) {
		fail("Invalid script token", offset);
		return Flow::Error;
	}
	const uint firstParam = !declaration.empty() && isToken(declaration.front(), "private") ? 3 : 2;
	uint argument = 0;
	for (uint i = firstParam; i < declaration.size() && declaration[i].kind != TokenKind::Newline; ++i) {
		if (declaration[i].kind == TokenKind::Word) {
			_local[declaration[i].value] = argument < arguments.size() ? arguments[argument] : Common::String();
			++argument;
		}
	}

	uint row = 0;
	uint statements = 0;
	while (row < _tokens.size()) {
		uint end = row;
		while (end < _tokens.size() && _tokens[end].kind != TokenKind::Newline)
			++end;
		if (end != row) {
			if (++statements > 1000000) {
				fail("MetaCard statement budget exhausted", _tokens[row].offset);
				return Flow::Error;
			}
			_resume = end + 1;
			const Flow flow = line(row, end);
			if (flow != Flow::Continue)
				return flow;
			row = _resume;
		} else {
			row = end + 1;
		}
	}

	if (!_blocks.empty()) {
		fail("Missing block terminator", _handler.end);
		return Flow::Error;
	}
	return Flow::Stop;
}

bool ScriptRuntime::addScript(const Common::String &source, uint *id) {
	Common::SharedPtr<Script> script(new Script());
	script->source = source;
	if (!indexHandlers(source, script->handlers))
		return false;
	if (id)
		*id = _scripts.size();
	_scripts.push_back(script);
	return true;
}

MessageResult ScriptRuntime::send(const Common::Array<uint> &path, const Common::String &message,
                                  const Common::Array<Common::String> &arguments, ScriptError &error) {
	error = ScriptError();
	return dispatch(path, 0, message, arguments, error, 0);
}

MessageResult ScriptRuntime::dispatch(const Common::Array<uint> &path, uint first, const Common::String &message,
                                      const Common::Array<Common::String> &arguments, ScriptError &error, uint depth, Common::String *value) {
	if (depth >= 64) {
		error.message = "MetaCard message nesting limit reached";
		error.handler = message;
		return MessageResult::Failed;
	}
	for (uint i = first; i < path.size(); ++i) {
		if (path[i] >= _scripts.size()) {
			error.message = "MetaCard message path contains an invalid object";
			error.handler = message;
			return MessageResult::Failed;
		}
		for (const Handler &handler : _scripts[path[i]]->handlers) {
			if (handler.kind != (value ? HandlerKind::Function : HandlerKind::Message) || !handler.name.equalsIgnoreCase(message))
				continue;
			Invocation call(*this, path, i, handler, error, depth, value);
			const Invocation::Flow result = call.run(arguments);
			if (result == Invocation::Flow::Error)
				return MessageResult::Failed;
			if (result != Invocation::Flow::Pass)
				return MessageResult::Handled;
			break;
		}
	}
	return MessageResult::Unhandled;
}

Common::String ScriptRuntime::global(const Common::String &name) const {
	const auto found = _globals.find(name);
	return found == _globals.end() ? Common::String() : found->_value;
}

} // namespace Alida
