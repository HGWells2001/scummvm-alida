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

#include "alida/bootstrap.h"

#include "common/debug.h"
#include "common/fs.h"
#include "common/ptr.h"
#include "common/stream.h"
#include "common/system.h"

namespace Alida {

namespace {

struct Selector {
	Common::String kind;
	Common::String key;
	bool byId = false;
};

bool splitReference(const Common::String &ref, Common::Array<Common::String> &parts) {
	uint start = 0;
	bool quoted = false;
	for (uint i = 0; i < ref.size(); ++i) {
		if (ref[i] == '"')
			quoted = !quoted;
		if (!quoted && i + 4 <= ref.size() && ref.substr(i, 4).equalsIgnoreCase(" of ")) {
			Common::String part = ref.substr(start, i - start);
			part.trim();
			parts.push_back(part);
			i += 3;
			start = i + 1;
		}
	}
	Common::String part = ref.substr(start);
	part.trim();
	parts.push_back(part);
	return !quoted && !part.empty();
}

bool readSelector(const Common::String &part, Selector &selector) {
	const size_t split = part.find(' ');
	if (split == Common::String::npos)
		return false;
	selector.kind = part.substr(0, split);
	selector.key = part.substr(split + 1);
	selector.key.trim();
	if (selector.key.hasPrefixIgnoreCase("id ")) {
		selector.byId = true;
		selector.key = selector.key.substr(3);
		selector.key.trim();
	}
	if (selector.key.size() >= 2 && selector.key.firstChar() == '"' && selector.key.lastChar() == '"')
		selector.key = selector.key.substr(1, selector.key.size() - 2);
	return !selector.key.empty();
}

bool matchesControl(const ControlRecord &control, const Selector &selector) {
	if ((selector.kind.equalsIgnoreCase("group") && control.kind != ControlKind::Group) ||
	    (selector.kind.equalsIgnoreCase("button") && control.kind != ControlKind::Button) ||
	    (selector.kind.equalsIgnoreCase("player") && control.kind != ControlKind::Player) ||
	    (selector.kind.equalsIgnoreCase("image") && control.kind != ControlKind::Image) ||
	    (selector.kind.equalsIgnoreCase("field") && control.kind != ControlKind::Field) ||
	    (selector.kind.equalsIgnoreCase("graphic") && control.kind != ControlKind::Graphic))
		return false;
	if (selector.byId)
		return Common::String::format("%u", control.object.id) == selector.key;
	return control.object.name.equalsIgnoreCase(selector.key);
}

bool canSelect(const Selector &selector) {
	return selector.kind.equalsIgnoreCase("group") || selector.kind.equalsIgnoreCase("button") ||
	       selector.kind.equalsIgnoreCase("player") || selector.kind.equalsIgnoreCase("image") ||
	       selector.kind.equalsIgnoreCase("field") || selector.kind.equalsIgnoreCase("graphic");
}

int findControl(const StackData &stack, int parent, const Selector &selector) {
	int match = -1;
	uint bestLayer = stack.cards.front().controlIds.size();
	for (uint i = 0; i < stack.controls.size(); ++i) {
		const ControlRecord &control = stack.controls[i];
		if (!matchesControl(control, selector))
			continue;

		int ancestor = control.parentIndex;
		uint root = i;
		while (ancestor >= 0 && ancestor != parent) {
			root = ancestor;
			ancestor = stack.controls[root].parentIndex;
		}
		if (ancestor != parent)
			continue;
		if (parent >= 0)
			return i;

		// Traverse the visible groups of the current card in card layer order.
		const Common::Array<uint32> &layers = stack.cards.front().controlIds;
		for (uint layer = 0; layer < bestLayer; ++layer) {
			if (stack.controls[root].object.id == layers[layer]) {
				bestLayer = layer;
				match = i;
				break;
			}
		}
	}
	return match;
}

Common::String rectString(const Common::Rect &rect) {
	return Common::String::format("%d,%d,%d,%d", rect.left, rect.top, rect.right, rect.bottom);
}

bool parseCoordinate(const Common::String &text, int &coordinate) {
	char *end;
	const long value = strtol(text.c_str(), &end, 10);
	if (end == text.c_str() || *end != 0 || value < -32768 || value > 32767)
		return false;
	coordinate = value;
	return true;
}

bool parseCoordinates(const Common::String &value, int *coordinates, uint count) {
	uint start = 0;
	for (uint i = 0; i < count; ++i) {
		const size_t comma = value.find(',', start);
		if ((comma == Common::String::npos) != (i == count - 1))
			return false;
		Common::String field = value.substr(start, comma == Common::String::npos ? comma : comma - start);
		field.trim();
		if (!parseCoordinate(field, coordinates[i]))
			return false;
		if (comma != Common::String::npos)
			start = comma + 1;
	}
	return true;
}

class BootstrapHost : public ScriptHost {
public:
	BootstrapHost(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
	              StackData &mainStack, Common::Array<StackData> &substacks)
		: _system(system), _root(root), _projector(projector), _mainStack(mainStack), _substacks(substacks) {}

	bool getProperty(uint script, const Common::String &ref, Common::String &value) override;
	bool setProperty(uint script, const Common::String &ref, const Common::String &value) override;
	bool pathExists(const Common::String &path, bool directory, bool &exists) override;
	bool openFile(const Common::String &path, bool open) override;
	bool readFile(const Common::String &path, uint length, Common::String &value) override;
	bool runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) override;

private:
	bool resolveProperty(const Common::String &ref, Common::String &property, ObjectHeader *&object,
	                     ControlRecord *&control);
	bool resourceNode(const Common::String &path, Common::FSNode &node) const;

	OSystem &_system;
	const Common::FSNode &_root;
	const Common::FSNode &_projector;
	StackData &_mainStack;
	Common::Array<StackData> &_substacks;
	Common::StringMap _settings;
	Common::String _openPath;
	Common::ScopedPtr<Common::SeekableReadStream> _file;
	uint16 _playLoudness = 100;
};

bool BootstrapHost::resolveProperty(const Common::String &ref, Common::String &property,
                                    ObjectHeader *&object, ControlRecord *&control) {
	Common::Array<Common::String> parts;
	if (!splitReference(ref, parts))
		return false;

	property = parts[0];
	object = nullptr;
	control = nullptr;
	if (parts.size() == 1)
		return true;

	int index = parts.size() - 1;
	StackData *stack = &_mainStack;
	Selector terminal;
	if (parts[index].equalsIgnoreCase("this stack")) {
		--index;
	} else if (readSelector(parts[index], terminal) && terminal.kind.equalsIgnoreCase("stack") && !terminal.byId) {
		if (!_mainStack.header.object.name.equalsIgnoreCase(terminal.key)) {
			stack = nullptr;
			for (StackData &candidate : _substacks) {
				if (candidate.header.object.name.equalsIgnoreCase(terminal.key)) {
					stack = &candidate;
					break;
				}
			}
			if (!stack)
				return false;
		}
		--index;
	}

	object = &stack->header.object;
	int parent = -1;
	for (; index > 0; --index) {
		Selector selector;
		if (!readSelector(parts[index], selector) || !canSelect(selector))
			return false;
		parent = findControl(*stack, parent, selector);
		if (parent < 0)
			return false;
		control = &stack->controls[parent];
		object = &control->object;
	}
	return true;
}

bool BootstrapHost::getProperty(uint script, const Common::String &ref, Common::String &value) {
	if (ref.equalsIgnoreCase("screenLoc")) {
		value = Common::String::format("%d,%d", _system.getWidth() / 2, _system.getHeight() / 2);
		return true;
	}
	if (ref.equalsIgnoreCase("QTEffects")) {
		value.clear();
		return true;
	}

	Common::String property;
	ObjectHeader *object;
	ControlRecord *control;
	if (!resolveProperty(ref, property, object, control))
		return false;

	if (!object) {
		if (property.equalsIgnoreCase("playLoudness")) {
			value = Common::String::format("%u", _playLoudness);
			return true;
		}
		const auto found = _settings.find(property);
		if (found == _settings.end())
			return false;
		value = found->_value;
		return true;
	}
	if (property.equalsIgnoreCase("filename") && !control) {
		value = _projector.getPath().toString('/');
		return true;
	}
	if (property.equalsIgnoreCase("rect")) {
		value = rectString(object->bounds);
		return true;
	}
	if (property.equalsIgnoreCase("name")) {
		value = object->name;
		return true;
	}
	if (control && control->kind == ControlKind::Player) {
		if (property.equalsIgnoreCase("playLoudness")) {
			value = Common::String::format("%u", control->playLoudness);
			return true;
		}
		if (property.equalsIgnoreCase("paused")) {
			value = control->playing ? "false" : "true";
			return true;
		}
	}
	if (property.equalsIgnoreCase("text") && control && control->kind == ControlKind::Button) {
		value = control->menuText;
		return true;
	}
	return false;
}

bool BootstrapHost::setProperty(uint script, const Common::String &ref, const Common::String &value) {
	Common::String property;
	ObjectHeader *object;
	ControlRecord *control;
	if (!resolveProperty(ref, property, object, control))
		return false;

	if (object && property.equalsIgnoreCase("name")) {
		object->name = value;
		return true;
	}
	if (object && property.equalsIgnoreCase("rect")) {
		int rect[4];
		if (!parseCoordinates(value, rect, ARRAYSIZE(rect)) || rect[0] > rect[2] || rect[1] > rect[3])
			return false;
		object->bounds = Common::Rect(rect[0], rect[1], rect[2], rect[3]);
		return true;
	}
	if (object && property.equalsIgnoreCase("loc")) {
		int coords[2];
		if (!parseCoordinates(value, coords, ARRAYSIZE(coords)))
			return false;
		const int x = coords[0] - object->bounds.width() / 2;
		const int y = coords[1] - object->bounds.height() / 2;
		if (x < -32768 || y < -32768 || x + object->bounds.width() > 32767 || y + object->bounds.height() > 32767)
			return false;
		object->bounds.moveTo(x, y);
		return true;
	}
	if (control && property.equalsIgnoreCase("text") && control->kind == ControlKind::Button) {
		control->menuText = value;
		return true;
	}
	if (control) {
		uint32 flag = 0;
		if (property.equalsIgnoreCase("cantSelect")) {
			if (!value.equalsIgnoreCase("true") && !value.equalsIgnoreCase("false"))
				return false;
			const uint16 mask = 1u << 9;
			if (value.equalsIgnoreCase("true"))
				object->extraFlags |= mask;
			else
				object->extraFlags &= ~mask;
			return true;
		}
		if (control->kind == ControlKind::Player && property.equalsIgnoreCase("alwaysBuffer"))
			flag = 1u << 15;
		if (control->kind == ControlKind::Button && property.equalsIgnoreCase("autoHilite"))
			flag = 1u << 15;
		if (flag) {
			if (!value.equalsIgnoreCase("true") && !value.equalsIgnoreCase("false"))
				return false;
			if (value.equalsIgnoreCase("true"))
				object->flags |= flag;
			else
				object->flags &= ~flag;
			return true;
		}
		if (control->kind == ControlKind::Player && property.equalsIgnoreCase("playLoudness")) {
			int volume;
			if (!parseCoordinate(value, volume) || volume < 0 || volume > 100)
				return false;
			control->playLoudness = volume;
			return true;
		}
		return false;
	}
	if (!object && property.equalsIgnoreCase("playLoudness")) {
		int volume;
		if (!parseCoordinate(value, volume) || volume < 0 || volume > 100)
			return false;
		_playLoudness = volume;
		return true;
	}

	// Presentation preferences are kept for the active session.
	static const char *const settings[] = {
		"lockErrorDialogs", "syncRate", "decorations", "backgroundColor", "resizable",
		"dontUseQTEffects", "screenGamma", "effectRate", "backDrop", "allowInterrupts"
	};
	for (const char *name : settings) {
		if (property.equalsIgnoreCase(name)) {
			_settings[ref] = value;
			return true;
		}
	}
	return false;
}

bool BootstrapHost::resourceNode(const Common::String &path, Common::FSNode &node) const {
	Common::String prefix = _root.getPath().toString('/');
	if (!prefix.hasSuffix("/"))
		prefix += '/';
	if (!path.hasPrefixIgnoreCase(prefix))
		return false;

	Common::String relative = path.substr(prefix.size());
	while (relative.hasSuffix("/"))
		relative.deleteLastChar();
	if (relative.empty()) {
		node = _root;
		return true;
	}
	node = _root;
	const Common::StringArray components = Common::Path(relative, '/').splitComponents();
	for (const Common::String &part : components) {
		if (part.empty() || part == "." || part == ".." || part.contains(':') || part.contains('\\'))
			return false;
		if (!node.isDirectory()) {
			node = Common::FSNode();
			return true;
		}
		node = node.getChild(part);
	}
	return true;
}

bool BootstrapHost::pathExists(const Common::String &path, bool directory, bool &exists) {
	Common::FSNode node;
	if (!resourceNode(path, node))
		return false;
	exists = node.exists() && (directory == node.isDirectory());
	return true;
}

bool BootstrapHost::openFile(const Common::String &path, bool open) {
	if (!open) {
		if (!_file || !_openPath.equalsIgnoreCase(path))
			return false;
		_file.reset();
		_openPath.clear();
		return true;
	}
	if (_file)
		return false;

	Common::FSNode node;
	if (!resourceNode(path, node) || !node.exists() || node.isDirectory())
		return false;
	_file.reset(node.createReadStream());
	if (!_file)
		return false;

	_openPath = path;
	return true;
}

bool BootstrapHost::readFile(const Common::String &path, uint length, Common::String &value) {
	if (!_file || !_openPath.equalsIgnoreCase(path))
		return false;
	Common::Array<char> data(length);
	const uint read = length ? _file->read(data.data(), length) : 0;
	value = read ? Common::String(data.data(), read) : Common::String();
	return !_file->err();
}

bool BootstrapHost::runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) {
	if ((name.equalsIgnoreCase("lock") || name.equalsIgnoreCase("unlock")) &&
	    arguments.size() == 1 && arguments[0].equalsIgnoreCase("cursor")) {
		_settings["lockCursor"] = name.equalsIgnoreCase("lock") ? "true" : "false";
		return true;
	}
	if (arguments.size() == 1 && (name.equalsIgnoreCase("show") ||
	    name.equalsIgnoreCase("hide") || name.equalsIgnoreCase("stop"))) {
		Common::String property;
		ObjectHeader *object;
		ControlRecord *control;
		if (!resolveProperty("state of " + arguments[0], property, object, control) || !control)
			return false;
		if (name.equalsIgnoreCase("stop")) {
			if (control->kind != ControlKind::Player)
				return false;
			control->playing = false;
		} else if (name.equalsIgnoreCase("hide")) {
			object->flags &= ~(1u << 11);
		} else {
			object->flags |= 1u << 11;
		}
		return true;
	}
	return false;
}

} // namespace

MessageResult runBootstrap(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
                           StackData &mainStack, Common::Array<StackData> &substacks,
                           Common::String &language, ScriptError &error) {
	BootstrapHost host(system, root, projector, mainStack, substacks);
	ScriptRuntime runtime(host);
	if (!runtime.addScript(mainStack.header.object.script)) {
		error.message = "Could not index startup handlers";
		return MessageResult::Failed;
	}

	const MessageResult result = runtime.send({0}, "preOpenStack", {}, error);
	language = runtime.global("subTits");
	debug(1, "Alida: initial script state direction='%s', ambienceOff='%s'",
	      runtime.global("dirctn").c_str(), runtime.global("ambienceOff").c_str());
	return result;
}

} // namespace Alida
