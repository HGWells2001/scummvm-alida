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

#ifndef ALIDA_SCRIPT_RUNTIME_H
#define ALIDA_SCRIPT_RUNTIME_H

#include "alida/script.h"
#include "common/hash-str.h"
#include "common/ptr.h"

namespace Alida {

enum class MessageResult {
	Handled,
	Unhandled,
	Failed
};

struct ScriptError {
	Common::String message;
	Common::String handler;
	uint script = 0;
	uint line = 0;
};

class ScriptHost {
public:
	virtual ~ScriptHost() = default;
	virtual bool getProperty(uint script, const Common::String &reference, Common::String &value) = 0;
	virtual bool setProperty(uint script, const Common::String &reference, const Common::String &value) = 0;
	virtual bool pathExists(const Common::String &path, bool directory, bool &exists) { return false; }
	virtual bool openFile(const Common::String &path, bool open, bool write) { return false; }
	virtual bool readFile(const Common::String &path, uint length, Common::String &value) { return false; }
	virtual bool readFileLines(const Common::String &path, uint count, Common::String &value) { return false; }
	virtual bool writeFile(const Common::String &path, const Common::String &value) { return false; }
	virtual bool askFile(const Common::String &prompt, Common::String &path) { return false; }
	virtual bool callFunction(uint script, const Common::String &name, const Common::Array<Common::String> &arguments,
	                          Common::String &value) { return false; }
	virtual bool sendMessage(uint script, const Common::String &target, const Common::String &message,
	                         uint ticks, uint32 &pendingId) { return false; }
	virtual bool waitTicks(uint ticks) { return false; }
	virtual bool bypassWaitUntil(const Common::String &condition) const { return false; }
	virtual bool runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) = 0;
};

class ScriptRuntime {
public:
	explicit ScriptRuntime(ScriptHost &host) : _host(host) {}

	// Script IDs are assigned in order. Parent resolution is supplied as a
	// message path because a shared control can appear on different cards.
	bool addScript(const Common::String &source, uint *id = nullptr);
	MessageResult send(const Common::Array<uint> &path, const Common::String &message,
	                   const Common::Array<Common::String> &arguments, ScriptError &error);
	Common::String global(const Common::String &name) const;
	const Common::StringMap &globals() const { return _globals; }
	const Common::String &itemDelimiter() const { return _itemDelimiter; }
	void restoreState(const Common::StringMap &globals, const Common::String &itemDelimiter) {
		_globals = globals;
		_itemDelimiter = itemDelimiter;
	}
	void setGlobal(const Common::String &name, const Common::String &value) { _globals[name] = value; }

private:
	using Variables = Common::StringMap;

	struct Script {
		Common::String source;
		Common::Array<Handler> handlers;
	};

	class Invocation;
	friend class Invocation;

	MessageResult dispatch(const Common::Array<uint> &path, uint first, const Common::String &message,
	                       const Common::Array<Common::String> &arguments, ScriptError &error, uint depth, Common::String *value = nullptr);

	ScriptHost &_host;
	Common::Array<Common::SharedPtr<Script>> _scripts;
	Variables _globals;
	Common::String _itemDelimiter = ",";
};

} // namespace Alida

#endif
