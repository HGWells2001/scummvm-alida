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
#include "common/events.h"
#include "common/fs.h"
#include "common/ptr.h"
#include "common/stream.h"
#include "common/substream.h"
#include "common/system.h"
#include "engines/util.h"
#include "graphics/cursorman.h"
#include "graphics/managed_surface.h"
#include "image/jpeg.h"
#include "image/png.h"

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

int findControl(const StackData &stack, uint card, int parent, const Selector &selector) {
	int match = -1;
	uint bestLayer = stack.cards[card].controlIds.size();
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
		const Common::Array<uint32> &layers = stack.cards[card].controlIds;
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

class CursorScope {
public:
	CursorScope() : _visible(CursorMan.showMouse(true)) {}
	~CursorScope() {
		if (_installed)
			CursorMan.popCursor();
		CursorMan.showMouse(_visible);
	}

	void select(const Graphics::Surface &surface, const Common::Point &hotspot) {
		// The PNG decoder supplies alpha for the DVD's transparent cursors.
		if (!_installed) {
			CursorMan.pushCursor(surface, hotspot.x, hotspot.y, 0);
			_installed = true;
		} else {
			CursorMan.replaceCursor(surface, hotspot.x, hotspot.y, 0);
		}
	}

private:
	bool _visible;
	bool _installed = false;
};

class BootstrapHost : public ScriptHost {
public:
	BootstrapHost(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
	              StackData &mainStack, Common::Array<StackData> &substacks)
		: _system(system), _root(root), _projector(projector), _mainStack(mainStack), _substacks(substacks), _runtime(*this), _currentStack(&mainStack) {
		// MetaCard expects a little-endian REG_DWORD. Use the transition
		// profile's threshold instead of reading the host Windows registry.
		const char virtualMhz[] = { '\xdc', '\x05', '\x00', '\x00' };
		_registry["HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0\\~MHz"] =
			Common::String(virtualMhz, sizeof(virtualMhz));
	}

	bool getProperty(uint script, const Common::String &ref, Common::String &value) override;
	bool setProperty(uint script, const Common::String &ref, const Common::String &value) override;
	bool pathExists(const Common::String &path, bool directory, bool &exists) override;
	bool openFile(const Common::String &path, bool open) override;
	bool readFile(const Common::String &path, uint length, Common::String &value) override;
	bool callFunction(uint script, const Common::String &name, const Common::Array<Common::String> &arguments,
	                  Common::String &value) override;
	bool runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) override;

	MessageResult start(ScriptError &error);
	Common::String language() const { return _runtime.global("subTits"); }
	Common::String direction() const { return _runtime.global("dirctn"); }
	Common::String ambience() const { return _runtime.global("ambienceOff"); }
	Common::String activeCard() const { return _currentStack->cards[_currentCard].object.name; }
	Common::Rect stackBounds() const { return _currentStack->header.object.bounds; }
	bool compose(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, uint &drawn, ScriptError &error) const;
	bool play(Common::SeekableReadStream &projector, ScriptError &error);
	bool readCursor(Common::SeekableReadStream &projector, Image::PNGDecoder &decoder, Common::Point &hotspot) const;

private:
	StackData *findStack(const Selector &selector) const;
	bool scriptId(const ObjectHeader &object, uint &id);
	bool cardMessage(const Common::String &message);
	bool go(const Common::String &destination);
	void visibleControls(Common::Array<uint> &order, int parent) const;
	bool pointerMessage(int control, const Common::String &message, ScriptError &error);
	bool resolveProperty(const Common::String &ref, Common::String &property, ObjectHeader *&object,
	                     ControlRecord *&control);
	bool resourceNode(const Common::String &path, Common::FSNode &node) const;

	OSystem &_system;
	const Common::FSNode &_root;
	const Common::FSNode &_projector;
	StackData &_mainStack;
	Common::Array<StackData> &_substacks;
	Common::StringMap _settings;
	Common::StringMap _registry;
	Common::String _openPath;
	Common::ScopedPtr<Common::SeekableReadStream> _file;
	uint16 _playLoudness = 100;
	ScriptRuntime _runtime;
	struct IndexedObject {
		const ObjectHeader *object;
		uint script;
	};
	Common::Array<IndexedObject> _scriptIds;
	StackData *_currentStack;
	uint _currentCard = 0;
	uint _navigationDepth = 0;
	bool _openedCard = false;
	ScriptError _eventError;
};

StackData *BootstrapHost::findStack(const Selector &selector) const {
	if (selector.kind.equalsIgnoreCase("stack") && !selector.byId) {
		if (_mainStack.header.object.name.equalsIgnoreCase(selector.key))
			return &_mainStack;
		for (StackData &candidate : _substacks) {
			if (candidate.header.object.name.equalsIgnoreCase(selector.key))
				return &candidate;
		}
	}
	return nullptr;
}

bool BootstrapHost::scriptId(const ObjectHeader &object, uint &id) {
	for (const IndexedObject &entry : _scriptIds) {
		if (entry.object == &object) {
			id = entry.script;
			return true;
		}
	}
	if (!_runtime.addScript(object.script, &id)) {
		_eventError.message = "Could not index a MetaCard object script";
		return false;
	}
	_scriptIds.push_back(IndexedObject{&object, id});
	return true;
}

bool BootstrapHost::cardMessage(const Common::String &message) {
	uint stack, card;
	if (!scriptId(_currentStack->header.object, stack) ||
	    !scriptId(_currentStack->cards[_currentCard].object, card))
		return false;
	return _runtime.send({card, stack}, message, {}, _eventError) != MessageResult::Failed;
}

MessageResult BootstrapHost::start(ScriptError &error) {
	uint id;
	if (!scriptId(_mainStack.header.object, id)) {
		error = _eventError;
		return MessageResult::Failed;
	}

	const MessageResult startup = _runtime.send({id}, "preOpenStack", {}, error);
	if (startup == MessageResult::Failed && !_eventError.message.empty())
		error = _eventError;
	return startup;
}

bool BootstrapHost::go(const Common::String &destination) {
	Selector selector;
	if (!readSelector(destination, selector) || _navigationDepth >= 16)
		return false;

	StackData *stack = _currentStack;
	uint card = 0;
	if (selector.kind.equalsIgnoreCase("stack")) {
		stack = findStack(selector);
		if (!stack)
			return false;
	} else if (selector.kind.equalsIgnoreCase("card")) {
		const auto matches = [&selector](const ObjectHeader &object) {
			if (selector.byId)
				return Common::String::format("%u", object.id) == selector.key;
			return object.name.equalsIgnoreCase(selector.key);
		};
		while (card < stack->cards.size() && !matches(stack->cards[card].object))
			++card;
		if (card == stack->cards.size())
			return false;
	} else {
		return false;
	}

	++_navigationDepth;
	const bool switchingStack = stack != _currentStack;
	bool ok = (!_openedCard || cardMessage("closeCard")) &&
	          (!switchingStack || cardMessage("closeStack"));
	if (ok) {
		_currentStack = stack;
		_currentCard = card;
		ok = (!switchingStack || cardMessage("preOpenStack")) &&
		     cardMessage("preOpenCard") &&
		     (!switchingStack || cardMessage("openStack")) &&
		     cardMessage("openCard");
		_openedCard = ok;
	}
	--_navigationDepth;
	return ok;
}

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
	StackData *stack = _currentStack;
	Selector terminal;
	if (parts[index].equalsIgnoreCase("this stack")) {
		--index;
	} else if (readSelector(parts[index], terminal) && terminal.kind.equalsIgnoreCase("stack") && !terminal.byId) {
		stack = findStack(terminal);
		if (!stack)
			return false;
		--index;
	}

	object = &stack->header.object;
	int parent = -1;
	for (; index > 0; --index) {
		Selector selector;
		if (!readSelector(parts[index], selector) || !canSelect(selector))
			return false;
		parent = findControl(*stack, stack == _currentStack ? _currentCard : 0, parent, selector);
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
	if (ref.equalsIgnoreCase("systemVersion")) {
		value = "Windows 5.1";
		return true;
	}
	if (ref.equalsIgnoreCase("QTVersion")) {
		value = "5.0";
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
	if (property.equalsIgnoreCase("visible") || property.equalsIgnoreCase("vis")) {
		value = (object->flags & (1u << 11)) ? "true" : "false";
		return true;
	}
	if (property.equalsIgnoreCase("filename") && control) {
		value = control->mediaPath;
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
		if (property.equalsIgnoreCase("filename") &&
		    (control->kind == ControlKind::Image || control->kind == ControlKind::Player)) {
			control->mediaPath = value;
			return true;
		}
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
		"dontUseQTEffects", "screenGamma", "effectRate", "backDrop", "allowInterrupts", "defaultCursor", "cursor"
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

bool BootstrapHost::callFunction(uint script, const Common::String &name,
                                 const Common::Array<Common::String> &arguments, Common::String &value) {
	if (name.equalsIgnoreCase("queryRegistry") && arguments.size() == 1) {
		const auto found = _registry.find(arguments[0]);
		value = found == _registry.end() ? Common::String() : found->_value;
		return true;
	}
	if (name.equalsIgnoreCase("setRegistry") && arguments.size() == 2) {
		_registry[arguments[0]] = arguments[1];
		value = "true";
		return true;
	}
	return false;
}

bool BootstrapHost::runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) {
	if (name.equalsIgnoreCase("go") && arguments.size() == 1)
		return go(arguments[0]);
	if (name.equalsIgnoreCase("unlock") && arguments.size() == 2 && arguments[0].equalsIgnoreCase("screen")) {
		_settings["visualEffect"] = arguments[1];
		_settings["lockScreen"] = "false";
		return true;
	}
	if ((name.equalsIgnoreCase("lock") || name.equalsIgnoreCase("unlock")) &&
	    arguments.size() == 1 && (arguments[0].equalsIgnoreCase("cursor") || arguments[0].equalsIgnoreCase("screen"))) {
		_settings[arguments[0].equalsIgnoreCase("screen") ? "lockScreen" : "lockCursor"] = name.equalsIgnoreCase("lock") ? "true" : "false";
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

void BootstrapHost::visibleControls(Common::Array<uint> &order, int parent) const {
	if (parent < 0) {
		const Common::Array<uint32> &layers = _currentStack->cards[_currentCard].controlIds;
		for (uint32 id : layers) {
			for (uint i = 0; i < _currentStack->controls.size(); ++i) {
				const ControlRecord &control = _currentStack->controls[i];
				if (control.parentIndex == -1 && control.object.id == id) {
					if (control.object.flags & (1u << 11)) {
						order.push_back(i);
						if (control.kind == ControlKind::Group)
							visibleControls(order, i);
					}
					break;
				}
			}
		}
		return;
	}

	for (uint i = parent + 1; i < _currentStack->controls.size(); ++i) {
		const ControlRecord &control = _currentStack->controls[i];
		if (control.parentIndex != parent || !(control.object.flags & (1u << 11)))
			continue;
		order.push_back(i);
		if (control.kind == ControlKind::Group)
			visibleControls(order, i);
	}
}

bool BootstrapHost::compose(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector,
                            uint &drawn, ScriptError &error) const {
	frame.clear(frame.format.RGBToColor(0, 0, 0));
	drawn = 0;
	Common::Array<uint> order;
	visibleControls(order, -1);
	for (uint index : order) {
		const ControlRecord &control = _currentStack->controls[index];
		if (control.kind != ControlKind::Image || control.object.bounds.isEmpty())
			continue;

		Common::ScopedPtr<Common::SeekableReadStream> stream;
		Image::JPEGDecoder jpeg;
		Image::PNGDecoder png;
		Image::ImageDecoder *decoder = nullptr;
		if (!control.mediaPath.empty()) {
			Common::FSNode image;
			if (resourceNode(control.mediaPath, image))
				stream.reset(image.createReadStream());
			if (control.mediaPath.hasSuffixIgnoreCase(".jpg") || control.mediaPath.hasSuffixIgnoreCase(".jpeg"))
				decoder = &jpeg;
			else if (control.mediaPath.hasSuffixIgnoreCase(".png"))
				decoder = &png;
		} else if (control.imageSize) {
			stream.reset(new Common::SeekableSubReadStream(&projector, control.imageOffset,
			                                               control.imageOffset + control.imageSize));
			const uint32 compression = control.object.flags & (3u << 17 | 1u << 22);
			if (compression == 2u << 17)
				decoder = &jpeg;
			else if (compression == 3u << 17)
				decoder = &png;
		} else {
			continue;
		}
		if (!stream || !decoder || !decoder->loadStream(*stream) || !decoder->getSurface()) {
			error.message = Common::String::format("Could not decode image %s on card %s",
			                                      control.object.name.c_str(), activeCard().c_str());
			return false;
		}

		const Graphics::Surface &image = *decoder->getSurface();
		if (image.format.aBits() != 0)
			frame.transBlitFrom(image, Common::Rect(image.w, image.h), control.object.bounds, &decoder->getPalette());
		else
			frame.blitFrom(image, Common::Rect(image.w, image.h), control.object.bounds, &decoder->getPalette());
		++drawn;
	}
	return true;
}

bool BootstrapHost::pointerMessage(int control, const Common::String &message, ScriptError &error) {
	Common::Array<uint> path;
	while (control >= 0) {
		const ControlRecord &record = _currentStack->controls[control];
		uint id;
		if (!scriptId(record.object, id)) {
			error = _eventError;
			return false;
		}
		path.push_back(id);
		control = record.parentIndex;
	}
	uint id;
	if (!scriptId(_currentStack->cards[_currentCard].object, id)) {
		error = _eventError;
		return false;
	}
	path.push_back(id);
	if (!scriptId(_currentStack->header.object, id)) {
		error = _eventError;
		return false;
	}
	path.push_back(id);
	if (_runtime.send(path, message, {}, error) == MessageResult::Failed) {
		if (!_eventError.message.empty())
			error = _eventError;
		return false;
	}
	return true;
}

bool BootstrapHost::readCursor(Common::SeekableReadStream &projector, Image::PNGDecoder &decoder,
                               Common::Point &hotspot) const {
	Common::String value = _settings.getValOrDefault("cursor");
	if (value.empty())
		value = _settings.getValOrDefault("defaultCursor");
	int id;
	if (!parseCoordinate(value, id) || id < 0)
		return false;

	for (const ControlRecord &control : _currentStack->controls) {
		if (control.object.id != (uint)id || control.kind != ControlKind::Image || !control.imageSize)
			continue;

		Common::SeekableSubReadStream source(&projector, control.imageOffset,
		                                     control.imageOffset + control.imageSize);
		hotspot = control.hotspot;
		return decoder.loadStream(source) && decoder.getSurface();
	}
	return false;
}

bool BootstrapHost::play(Common::SeekableReadStream &projector, ScriptError &error) {
	const Graphics::PixelFormat desired = Graphics::PixelFormat::createFormatRGBA32();
	const Common::Rect &stackBounds = _currentStack->header.object.bounds;
	initGraphics(stackBounds.width(), stackBounds.height(), &desired);
	Graphics::ManagedSurface frame(stackBounds.width(), stackBounds.height(), _system.getScreenFormat());
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	_system.copyRectToScreen(frame.getPixels(), frame.pitch, 0, 0, frame.w, frame.h);
	CursorScope cursor;
	Image::PNGDecoder cursorImage;
	Common::Point hotspot;
	if (readCursor(projector, cursorImage, hotspot))
		cursor.select(*cursorImage.getSurface(), hotspot);
	_system.updateScreen();

	Common::EventManager *events = _system.getEventManager();
	int hovered = -1;
	while (!events->shouldQuit() && !events->shouldReturnToLauncher()) {
		Common::Event event;
		bool dirty = false;
		while (events->pollEvent(event)) {
			if (event.type == Common::EVENT_QUIT || event.type == Common::EVENT_RETURN_TO_LAUNCHER)
				return true;
			if (event.type != Common::EVENT_MOUSEMOVE && event.type != Common::EVENT_LBUTTONDOWN &&
			    event.type != Common::EVENT_LBUTTONUP)
				continue;

			const StackData *beforeStack = _currentStack;
			const uint beforeCard = _currentCard;
			Common::Array<uint> order;
			visibleControls(order, -1);
			int target = -1;
			for (uint i = order.size(); i > 0; --i) {
				const ControlRecord &control = _currentStack->controls[order[i - 1]];
				if (!control.object.script.empty() && !(control.object.flags & (1u << 12)) &&
				    control.object.bounds.contains(event.mouse.x, event.mouse.y)) {
					target = order[i - 1];
					break;
				}
			}
			if (event.type == Common::EVENT_MOUSEMOVE && hovered != target) {
				if (hovered >= 0 && !pointerMessage(hovered, "mouseLeave", error))
					return false;
				if (target >= 0 && beforeStack == _currentStack && beforeCard == _currentCard &&
				    !pointerMessage(target, "mouseEnter", error))
					return false;
				hovered = target;
				dirty = true;
			} else if (event.type != Common::EVENT_MOUSEMOVE) {
				if (!pointerMessage(target, event.type == Common::EVENT_LBUTTONDOWN ? "mouseDown" : "mouseUp", error))
					return false;
				dirty = true;
			}

			if (beforeStack != _currentStack || beforeCard != _currentCard)
				hovered = -1;
		}
		if (dirty && !_settings.getValOrDefault("lockScreen").equalsIgnoreCase("true")) {
			if (!compose(frame, projector, drawn, error))
				return false;
			if (readCursor(projector, cursorImage, hotspot))
				cursor.select(*cursorImage.getSurface(), hotspot);
			_system.copyRectToScreen(frame.getPixels(), frame.pitch, 0, 0, frame.w, frame.h);
			_system.updateScreen();
		}
		_system.delayMillis(10);
	}
	return true;
}

} // namespace

MessageResult runBootstrap(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
                           Common::SeekableReadStream &projectorData, StackData &mainStack,
                           Common::Array<StackData> &substacks, bool verifyOnly,
                           Common::String &language, ScriptError &error) {
	BootstrapHost host(system, root, projector, mainStack, substacks);
	const MessageResult result = host.start(error);
	language = host.language();
	debug(1, "Alida: initial script state direction='%s', ambienceOff='%s'",
	      host.direction().c_str(), host.ambience().c_str());
	debug(1, "Alida: active startup card '%s'", host.activeCard().c_str());
	if (result != MessageResult::Handled)
		return result;

	if (verifyOnly) {
		const Common::Rect bounds = host.stackBounds();
		Graphics::ManagedSurface frame(bounds.width(), bounds.height(), Graphics::PixelFormat::createFormatRGBA32());
		uint drawn;
		if (!host.compose(frame, projectorData, drawn, error))
			return MessageResult::Failed;
		debug(1, "Alida: composed startup card with %u images", drawn);
		Image::PNGDecoder cursor;
		Common::Point hotspot;
		if (!host.readCursor(projectorData, cursor, hotspot)) {
			error.message = "Could not decode the initial MetaCard cursor";
			return MessageResult::Failed;
		}
		debug(1, "Alida: decoded startup cursor at hotspot %d,%d", hotspot.x, hotspot.y);
		return MessageResult::Handled;
	}

	return host.play(projectorData, error) ? MessageResult::Handled : MessageResult::Failed;
}

} // namespace Alida
