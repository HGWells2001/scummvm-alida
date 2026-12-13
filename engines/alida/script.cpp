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

#include "alida/script.h"

namespace Alida {

namespace {

struct ScriptLine {
	Common::String words[3];
	uint count = 0;
	uint start = 0;
	uint next = 0;
};

bool isIdentifierChar(byte c) {
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9') || c == '_' || c >= 128;
}

ScriptLine nextLine(const Common::String &script, uint start, bool &inComment) {
	ScriptLine line;
	line.start = start;
	uint pos = start;
	bool quoted = false;
	while (pos < script.size()) {
		const byte c = script[pos];
		if (c == '\r' || c == '\n') {
			++pos;
			if (c == '\r' && pos < script.size() && script[pos] == '\n')
				++pos;
			break;
		}

		const byte next = pos + 1 < script.size() ? script[pos + 1] : 0;
		if (inComment) {
			if (c == '*' && next == '/') {
				inComment = false;
				++pos;
			}
			++pos;
			continue;
		}

		if (!quoted && ((c == '-' && next == '-') || c == '#')) {
			while (pos < script.size() && script[pos] != '\r' && script[pos] != '\n')
				++pos;
			continue;
		}
		if (!quoted && c == '/' && next == '*') {
			inComment = true;
			pos += 2;
			continue;
		}

		if (c == '"')
			quoted = !quoted;
		if (!quoted && line.count < ARRAYSIZE(line.words) && isIdentifierChar(c)) {
			const uint first = pos++;
			while (pos < script.size() && isIdentifierChar(script[pos]))
				++pos;
			line.words[line.count++] = Common::String(script.c_str() + first, pos - first);
			continue;
		}
		if (!line.count && c != ' ' && c != '\t')
			line.count = ARRAYSIZE(line.words);
		++pos;
	}
	line.next = pos;
	return line;
}

bool getHandlerKind(const Common::String &word, HandlerKind &kind) {
	if (word.equalsIgnoreCase("on") || word.equalsIgnoreCase("command"))
		kind = HandlerKind::Message;
	else if (word.equalsIgnoreCase("function"))
		kind = HandlerKind::Function;
	else if (word.equalsIgnoreCase("getProp"))
		kind = HandlerKind::GetProperty;
	else if (word.equalsIgnoreCase("setProp"))
		kind = HandlerKind::SetProperty;
	else
		return false;
	return true;
}

} // namespace

bool indexHandlers(const Common::String &script, Common::Array<Handler> &handlers) {
	Common::Array<Handler> found;
	Handler current;
	bool inComment = false;
	uint pos = 0;
	while (pos < script.size()) {
		const ScriptLine line = nextLine(script, pos, inComment);
		pos = line.next;
		if (line.count < 2)
			continue;

		if (!current.name.empty() && line.words[0].equalsIgnoreCase("end") &&
		    line.words[1].equalsIgnoreCase(current.name)) {
			current.end = line.start;
			found.push_back(current);
			current.name.clear();
			continue;
		}

		const uint keyword = line.words[0].equalsIgnoreCase("private") ? 1 : 0;
		HandlerKind kind;
		if (line.count <= keyword + 1 || !getHandlerKind(line.words[keyword], kind))
			continue;

		if (!current.name.empty() || line.words[keyword + 1].empty())
			return false;
		current.kind = kind;
		current.name = line.words[keyword + 1];
		current.declaration = line.start;
		current.body = line.next;
	}

	if (inComment || !current.name.empty())
		return false;
	handlers = found;
	return true;
}

} // namespace Alida
