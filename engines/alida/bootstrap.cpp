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
#include "alida/media.h"

#include "common/config-manager.h"
#include "common/debug.h"
#include "common/events.h"
#include "common/fs.h"
#include "common/hashmap.h"
#include "common/memstream.h"
#include "common/ptr.h"
#include "common/random.h"
#include "common/savefile.h"
#include "common/serializer.h"
#include "common/stream.h"
#include "common/substream.h"
#include "common/system.h"
#include "common/translation.h"
#include "engines/engine.h"
#include "engines/util.h"
#include "graphics/cursorman.h"
#include "graphics/font.h"
#include "graphics/fontman.h"
#include "graphics/managed_surface.h"
#include "gui/message.h"
#include "gui/widgets/popup.h"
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
	if (selector.kind.equalsIgnoreCase("cd"))
		selector.kind = "card";
	if (selector.kind.equalsIgnoreCase("btn"))
		selector.kind = "button";
	if (selector.kind.equalsIgnoreCase("card") &&
	    (selector.key.hasPrefixIgnoreCase("button ") || selector.key.hasPrefixIgnoreCase("btn "))) {
		selector.kind = "button";
		selector.key = selector.key.substr(selector.key.find(' ') + 1);
	}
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

int findCard(const StackData &stack, const Selector &selector) {
	for (uint card = 0; card < stack.cards.size(); ++card) {
		const ObjectHeader &object = stack.cards[card].object;
		if (selector.byId ? Common::String::format("%u", object.id) == selector.key :
		                   object.name.equalsIgnoreCase(selector.key))
			return card;
	}
	return -1;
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

bool isCursorImage(const ControlRecord &control) {
	static const uint32 cursorIds[] = {1008, 1009, 1010, 1026, 1049, 1050, 1102, 1109, 1143, 1144, 1918, 1919, 3674};
	if (control.kind != ControlKind::Image || !control.imageSize)
		return false;
	for (uint32 id : cursorIds) {
		if (control.object.id == id)
			return true;
	}
	return false;
}

struct CursorImage {
	Image::PNGDecoder image;
	Common::Point hotspot;
};

class CursorScope {
public:
	CursorScope() : _visible(CursorMan.isVisible()) {
		CursorMan.setDefaultArrowCursor(true);
	}
	~CursorScope() {
		CursorMan.popCursor();
		CursorMan.popCursorPalette();
		CursorMan.showMouse(_visible);
	}

	bool changeRequested(const Common::String &selection) {
		if (_selection == selection)
			return false;
		_selection = selection;
		return true;
	}

private:
	bool _visible;
	Common::String _selection;
};

class BootstrapHost : public ScriptHost, public SaveGameSession {
public:
	BootstrapHost(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
	              StackData &mainStack, Common::Array<StackData> &substacks)
		: _system(system), _root(root), _projector(projector), _mainStack(mainStack), _substacks(substacks), _runtime(*this), _currentStack(&mainStack) {
		// MetaCard expects a little-endian REG_DWORD. Use the transition
		// profile's threshold instead of reading the host Windows registry.
		const char virtualMhz[] = { '\xdc', '\x05', '\x00', '\x00' };
		_registry["HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0\\~MHz"] =
			Common::String(virtualMhz, sizeof(virtualMhz));
		_runtime.setGlobal("mD", "0");
	}

	bool getProperty(uint script, const Common::String &ref, Common::String &value) override;
	bool setProperty(uint script, const Common::String &ref, const Common::String &value) override;
	bool pathExists(const Common::String &path, bool directory, bool &exists) override;
	bool openFile(const Common::String &path, bool open, bool write) override;
	bool readFile(const Common::String &path, uint length, Common::String &value) override;
	bool readFileLines(const Common::String &path, uint count, Common::String &value) override;
	bool writeFile(const Common::String &path, const Common::String &value) override;
	bool askFile(const Common::String &prompt, Common::String &path) override;
	bool callFunction(uint script, const Common::String &name, const Common::Array<Common::String> &arguments,
	                  Common::String &value) override;
	bool sendMessage(uint script, const Common::String &target, const Common::String &message,
	                 uint ticks, uint32 &pendingId) override;
	bool waitTicks(uint ticks) override;
	bool bypassWaitUntil(const Common::String &condition) const override;
	bool runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) override;

	MessageResult start(ScriptError &error);
	Common::String language() const { return _runtime.global("subTits"); }
	Common::String direction() const { return _runtime.global("dirctn"); }
	Common::String ambience() const { return _runtime.global("ambienceOff"); }
	Common::String selectors() const { return _runtime.global("selectors"); }
	Common::String activeCard() const { return _currentStack->cards[_currentCard].object.name; }
	Common::Rect stackBounds() const { return _currentStack->header.object.bounds; }
	bool compose(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, uint &drawn, ScriptError &error);
	bool play(Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyNewGame(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPrisonClues(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyLightPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool rideLightTransport(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPotAccess(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPlanetPots(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyMoonPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifySwitchFlyer(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyConservatoryModel(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifySwitchSetting(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyFretPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPeghead(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool exitPlanetPot(const Common::String &region, ScriptError &error);
	bool enterPlanetPot(const Common::String &region, ScriptError &error);
	bool activatePlanetPot(ScriptError &error);
	bool enterPegheadController(const char *destination, ScriptError &error);
	bool leavePegheadController(const char *destination, ScriptError &error);
	bool verifyArinVault(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool approachStrummer(ScriptError &error, bool armMainVault = false);
	bool verifyStudyPrison(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPrisonEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyTurretMarbles(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyGoodEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyVaultFinales(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyAlphabeter(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyExactSave(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyBud(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyBudShaft(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyMenus(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPlanetSwitches(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPlanetFlyer(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyJackAndLift(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyMangroveTables(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyMangroveDoorView(uint hut, Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyJackObservatory(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool readCursor(Common::SeekableReadStream &projector, Image::PNGDecoder &decoder, Common::Point &hotspot) const;

private:
	struct StackPosition {
		StackData *stack = nullptr;
		uint card = 0;

		StackPosition() = default;
		StackPosition(StackData *stackData, uint cardIndex) : stack(stackData), card(cardIndex) {}
	};

	struct PendingMessage {
		uint32 deadline;
		uint id;
		StackPosition position;
		Common::Array<uint> path;
		Common::String message;
	};

	struct SavedLocation {
		uint32 stack;
		uint32 card;

		SavedLocation(uint32 stackIndex = 0, uint32 cardIndex = 0) : stack(stackIndex), card(cardIndex) {}
	};

	struct SavedEvent {
		SavedLocation location;
		uint32 remaining = 0;
		uint32 id = 0;
		Common::Array<uint32> objectIndexes;
		Common::String message;
	};

	struct SessionSnapshot {
		Common::String dvdRoot;
		Common::StringMap settings;
		Common::StringMap registry;
		Common::StringMap globals;
		Common::String delimiter;
		Common::Array<StackData> stacks;
		SavedLocation location;
		Common::Array<SavedLocation> history;
		Common::Array<SavedEvent> events;
		uint32 nextEvent = 0;
		uint32 ticks = 0;
		uint32 randomSeed = 0;
		uint16 loudness = 100;
	};

	static uint32 milliseconds(uint ticks);
	uint32 scriptTicks() const;
	StackData &snapshotStack(uint index);
	uint snapshotStackIndex(const StackData *stack) const;
	static const ObjectHeader *snapshotObject(const StackData &stack, uint index);
	bool validLocation(const SavedLocation &location) const;
	bool captureSnapshot(SessionSnapshot &state) const;
	bool restoreSnapshot(SessionSnapshot &state, ScriptError &error);
	static bool syncSnapshot(Common::Serializer &serializer, SessionSnapshot &state);
	bool saveOriginalGame(Common::WriteStream &stream, ScriptError &error);
	bool loadOriginalGame(Common::SeekableReadStream &stream, ScriptError &error);
	bool saveExactGame(Common::WriteStream &stream, ScriptError &error);
	bool loadExactGame(Common::SeekableReadStream &stream, ScriptError &error);

	bool dispatch(const Common::Array<uint> &path, StackPosition position, const Common::String &message,
	              const Common::Array<Common::String> &arguments = {});
	bool resolveMessageTarget(const Common::String &ref, StackPosition &position, Common::Array<uint> &path);
	bool controlPath(StackPosition position, int control, Common::Array<uint> &path);
	bool deliverPending();
	bool closeStack(const Common::String &target);
	StackData *findStack(const Selector &selector) const;
	bool scriptId(const ObjectHeader &object, uint &id);
	bool cardMessage(const Common::String &message);
	bool go(const Common::String &destination);
	void visibleControls(Common::Array<uint> &order, int parent, bool includeVideoLayers = false) const;
	bool isMenuButton(const ControlRecord &control) const;
	bool openMenu(int target, ScriptError &error);
	bool selectMenuItem(int target, uint line, const Common::String &label, ScriptError &error);
	bool pointerMessage(int control, const Common::String &message, ScriptError &error);
	int hitControl(const Common::Point &position) const;
	int hitControl(const Common::Point &position, const Common::Array<uint> &order) const;
	uint controlLayer(const ControlRecord *target) const;
	uint controlLayer(uint index, const ControlRecord *target, uint &layer) const;
	bool findHotspot(const Common::String &name, int &target, Common::Point &point, ScriptError &error);
	bool clickControl(const Common::String &name, const Common::String &message, ScriptError &error);
	bool dragControl(const Common::String &name, const Common::Point &delta, ScriptError &error);
	bool followHotspots(const Common::Array<Common::String> &names, const char *destination, ScriptError &error);
	bool enterFlyerCode(const char *state, const char *solution, ScriptError &error);
	bool verifySelector(uint house, uint position, uint target, ScriptError &error);
	bool verifyLogbook(ScriptError &error);
	bool verifyWharfView(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPioneerMovieReplacement(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool setFretSelectors(const Common::String &solution, ScriptError &error);
	bool verifyFretCodeClue(ScriptError &error);
	bool armVault(const char *state, ScriptError &error);
	bool approachFinalVaults(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyBalconyEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifySaveRoundtrip(int slot, const char *destination, ScriptError &error, bool legacy = true);
	bool canSaveGame() const override;
	bool canLoadGame() const override;
	bool saveGame(Common::WriteStream &stream, ScriptError &error) override;
	bool loadGame(Common::SeekableReadStream &stream, ScriptError &error) override;
	bool verifySeaForts(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	bool verifyPioneerSelectors(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error);
	const ObjectHeader *scriptObject(uint script) const;
	ControlRecord *scriptControl(uint script);
	bool refreshFrame(ScriptError &error);
	bool playVisualEffect(const Common::String &command);
	void presentFrame(const Graphics::ManagedSurface &frame);
	void updateCursor();
	void presentCursor();
	void initDisplay(uint width, uint height, const Graphics::PixelFormat &format);
	Common::String cursorSelection() const;
	void discardStoppedVideoFrames();
	void replaceStoppedMovieWithImage(const ControlRecord &image, const Common::String &filename);
	bool openingPictureMatches(const Graphics::ManagedSurface &frame) const;
	bool drawImageLayer(Graphics::ManagedSurface &frame, const ControlRecord &control, Common::SeekableReadStream &projector,
	                    uint &drawn, ScriptError &error);
	PlayerPlayback *playback(const ControlRecord &control) const;
	const Image::ImageDecoder *loadImage(const ControlRecord &control, Common::SeekableReadStream &projector);
	bool drawPlayerFrame(Graphics::ManagedSurface &frame, const ControlRecord &control, bool playingOnly) const;
	bool startPlayer(ControlRecord &control, bool restoring = false);
	void resetPlayer(ControlRecord &control);
	bool updatePlayers();
	bool consumeMovieClick(const Common::Event &event);
	bool pumpWaitEvents(PlayerPlayback *transition = nullptr);
	void playMangroveTransition();
	bool nextEvent(Common::Event &event);
	bool resolveProperty(uint script, const Common::String &ref, Common::String &property, ObjectHeader *&object,
	                     ControlRecord *&control);
	bool resourceNode(const Common::String &path, Common::FSNode &node) const;
	bool isLanguageFile(const Common::String &path) const;

	OSystem &_system;
	const Common::FSNode &_root;
	const Common::FSNode &_projector;
	StackData &_mainStack;
	Common::Array<StackData> &_substacks;
	Common::StringMap _settings;
	Common::StringMap _registry;
	Common::String _openPath;
	byte _languageByte = 0;
	bool _writingLanguage = false;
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
	StackPosition _messagePosition;
	Common::Array<StackPosition> _stackHistory;
	Common::Array<PendingMessage> _pending;
	uint _nextPendingId = 1;
	bool _dispatchedPending = false;
	uint _dispatchDepth = 0;
	uint _menuHistory = 0;
	bool _quit = false;
	Graphics::ManagedSurface *_frame = nullptr;
	Graphics::ManagedSurface _subtitleFrame;
	Common::SeekableReadStream *_displayProjector = nullptr;
	Common::Array<Common::SharedPtr<PlayerPlayback>> _players;
	struct CachedImage {
		Common::String path;
		int64 offset;
		Common::SharedPtr<Image::ImageDecoder> decoder;
	};
	Common::Array<CachedImage> _imageCache;
	Common::Array<Common::Event> _queuedInput;
	Common::Point _pointerPosition;
	Common::RandomSource _randomSource{"alida"};
	bool _present = false;
	Common::ScopedPtr<CursorScope> _cursor;
	Common::HashMap<Common::String, Common::SharedPtr<CursorImage>> _cursorImages;
	bool _checkOpeningPicture = false;
	bool _verifiedOpeningPicture = false;
	bool _probeAltKey = false;
	bool _skippedTemporaryMovie = false;
	bool _eatSkipRelease = false;
	bool _saveFileOpen = false;
	bool _legacyVerificationSave = false;
	uint32 _tickOffset = 0;
	Common::WriteStream *_saveOutput = nullptr;
	Common::SeekableReadStream *_saveInput = nullptr;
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

uint32 BootstrapHost::milliseconds(uint ticks) {
	return (uint64(ticks) * 1000 + 59) / 60;
}

bool BootstrapHost::dispatch(const Common::Array<uint> &path, StackPosition position, const Common::String &message,
                             const Common::Array<Common::String> &arguments) {
	if (_dispatchDepth >= 64) {
		_eventError.message = "MetaCard event nesting limit reached";
		return false;
	}
	++_dispatchDepth;
	const StackPosition previous = _messagePosition;
	_messagePosition = position;
	ScriptError error;
	const MessageResult result = _runtime.send(path, message, arguments, error);
	_messagePosition = previous;
	--_dispatchDepth;
	if (result == MessageResult::Failed && _eventError.message.empty())
		_eventError = error;
	return result != MessageResult::Failed;
}

const ObjectHeader *BootstrapHost::scriptObject(uint script) const {
	for (const IndexedObject &entry : _scriptIds) {
		if (entry.script == script)
			return entry.object;
	}
	return nullptr;
}

ControlRecord *BootstrapHost::scriptControl(uint script) {
	const ObjectHeader *object = scriptObject(script);
	StackData *stack = _messagePosition.stack ? _messagePosition.stack : _currentStack;
	for (ControlRecord &control : stack->controls) {
		if (&control.object == object)
			return &control;
	}
	return nullptr;
}

bool BootstrapHost::resolveMessageTarget(const Common::String &ref, StackPosition &position, Common::Array<uint> &path) {
	// An unqualified named target refers to the current card after navigation.
	if (position.stack == _currentStack)
		position.card = _currentCard;
	Common::Array<Common::String> parts;
	if (!splitReference(ref, parts))
		return false;

	uint count = parts.size();
	Selector selector;
	if (!readSelector(parts[count - 1], selector))
		return false;
	if (selector.kind.equalsIgnoreCase("stack")) {
		StackData *stack = findStack(selector);
		if (!stack)
			return false;
		position = {stack, stack == _currentStack ? _currentCard : 0};
		if (--count == 0) {
			uint id;
			if (!scriptId(stack->header.object, id))
				return false;
			path.push_back(id);
			return true;
		}
		if (!readSelector(parts[count - 1], selector))
			return false;
	}

	if (selector.kind.equalsIgnoreCase("card")) {
		const int card = findCard(*position.stack, selector);
		if (card < 0)
			return false;
		position.card = card;
		--count;
	}

	int parent = -1;
	while (count) {
		if (!readSelector(parts[--count], selector) || !canSelect(selector))
			return false;
		parent = findControl(*position.stack, position.card, parent, selector);
		if (parent < 0)
			return false;
	}
	return controlPath(position, parent, path);
}

bool BootstrapHost::sendMessage(uint script, const Common::String &target, const Common::String &message,
                                uint ticks, uint32 &pendingId) {
	StackPosition position = _messagePosition.stack ? _messagePosition : StackPosition{_currentStack, _currentCard};
	Common::Array<uint> path;
	if (target.equalsIgnoreCase("me")) {
		const ObjectHeader *sender = scriptObject(script);
		if (sender == &position.stack->header.object) {
			path.push_back(script);
		} else if (sender == &position.stack->cards[position.card].object) {
			if (!controlPath(position, -1, path))
				return false;
		} else {
			uint index = 0;
			while (index < position.stack->controls.size() && &position.stack->controls[index].object != sender)
				++index;
			if (index == position.stack->controls.size() || !controlPath(position, index, path))
				return false;
		}
	} else if (!resolveMessageTarget(target, position, path)) {
		return false;
	}

	if (!ticks)
		return dispatch(path, position, message);

	pendingId = _nextPendingId++;
	_pending.push_back(PendingMessage{_system.getMillis() + milliseconds(ticks), pendingId, position, path, message});
	return true;
}

bool BootstrapHost::deliverPending() {
	const uint32 now = _system.getMillis();
	for (uint i = 0; i < _pending.size();) {
		if (int32(now - _pending[i].deadline) < 0) {
			++i;
			continue;
		}
		const PendingMessage pending = _pending[i];
		_pending.remove_at(i);
		_dispatchedPending = true;
		if (!dispatch(pending.path, pending.position, pending.message))
			return false;
	}
	return true;
}

bool BootstrapHost::closeStack(const Common::String &target) {
	if (!target.equalsIgnoreCase("this stack")) {
		Selector selector;
		if (!readSelector(target, selector) || findStack(selector) != _currentStack)
			return false;
	}
	if (!cardMessage("closeCard") || !cardMessage("closeStack"))
		return false;
	if (_stackHistory.empty()) {
		_quit = true;
		return true;
	}
	const StackPosition previous = _stackHistory.back();
	_stackHistory.pop_back();
	discardStoppedVideoFrames();
	_currentStack = previous.stack;
	_currentCard = previous.card;
	_openedCard = true;
	return true;
}

bool BootstrapHost::cardMessage(const Common::String &message) {
	uint stack, card;
	if (!scriptId(_currentStack->header.object, stack) ||
	    !scriptId(_currentStack->cards[_currentCard].object, card))
		return false;
	return dispatch({card, stack}, {_currentStack, _currentCard}, message);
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
		const int found = findCard(*stack, selector);
		if (found < 0)
			return false;
		card = found;
	} else {
		return false;
	}

	++_navigationDepth;
	const bool switchingStack = stack != _currentStack;
	const StackPosition previous{_currentStack, _currentCard};
	bool ok = switchingStack || !_openedCard || cardMessage("closeCard");
	if (ok) {
		if (switchingStack)
			_stackHistory.push_back(previous);
		if (!switchingStack && activeCard() == "mangrovesEntrySecond" &&
		    stack->cards[card].object.name.equalsIgnoreCase("mangrovesEntryThird") && _runtime.global("spun") == "3")
			playMangroveTransition();
		if (switchingStack || card != _currentCard)
			discardStoppedVideoFrames();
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

bool BootstrapHost::resolveProperty(uint script, const Common::String &ref, Common::String &property,
                                    ObjectHeader *&object, ControlRecord *&control) {
	Common::Array<Common::String> parts;
	if (!splitReference(ref, parts))
		return false;

	property = parts[0];
	object = nullptr;
	control = nullptr;
	if (parts.size() == 1)
		return true;
	if (parts.size() == 2 && parts[1].equalsIgnoreCase("me")) {
		control = scriptControl(script);
		if (control) {
			object = &control->object;
			return true;
		}
		const ObjectHeader *sender = scriptObject(script);
		const StackPosition position = _messagePosition.stack ? _messagePosition : StackPosition{_currentStack, _currentCard};
		if (sender == &position.stack->header.object)
			object = &position.stack->header.object;
		else if (sender == &position.stack->cards[position.card].object)
			object = &position.stack->cards[position.card].object;
		return object != nullptr;
	}

	int index = parts.size() - 1;
	StackData *stack = _messagePosition.stack ? _messagePosition.stack : _currentStack;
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
	uint card = stack == _currentStack ? _currentCard : (stack == _messagePosition.stack ? _messagePosition.card : 0);
	if (index > 0 && readSelector(parts[index], terminal) && terminal.kind.equalsIgnoreCase("card")) {
		const int found = findCard(*stack, terminal);
		if (found < 0)
			return false;
		card = found;
		object = &stack->cards[card].object;
		--index;
	}

	int parent = -1;
	for (; index > 0; --index) {
		Selector selector;
		if (!readSelector(parts[index], selector) || !canSelect(selector))
			return false;
		parent = findControl(*stack, card, parent, selector);
		if (parent < 0)
			return false;
		control = &stack->controls[parent];
		object = &control->object;
	}
	return true;
}

uint BootstrapHost::controlLayer(const ControlRecord *target) const {
	uint layer = 0;
	for (uint32 id : _currentStack->cards[_currentCard].controlIds) {
		for (uint i = 0; i < _currentStack->controls.size(); ++i) {
			const ControlRecord &control = _currentStack->controls[i];
			if (control.parentIndex >= 0 || control.object.id != id)
				continue;
			const uint found = controlLayer(i, target, layer);
			if (found)
				return found;
			break;
		}
	}
	return 0;
}

uint BootstrapHost::controlLayer(uint index, const ControlRecord *target, uint &layer) const {
	const ControlRecord &control = _currentStack->controls[index];
	++layer;
	if (&control == target)
		return layer;
	if (control.kind == ControlKind::Group) {
		for (uint child = index + 1; child < _currentStack->controls.size(); ++child) {
			if (_currentStack->controls[child].parentIndex != (int)index)
				continue;
			const uint found = controlLayer(child, target, layer);
			if (found)
				return found;
		}
	}
	return 0;
}

bool BootstrapHost::getProperty(uint script, const Common::String &ref, Common::String &value) {
	if (ref.equalsIgnoreCase("mouse")) {
		Common::EventManager *events = _system.getEventManager();
		if (events->getButtonState() && !waitTicks(1))
			return false;
		value = events->getButtonState() ? "down" : "up";
		return true;
	}
	if (ref.equalsIgnoreCase("mouseV") || ref.equalsIgnoreCase("mouseH")) {
		value = Common::String::format("%d", ref.equalsIgnoreCase("mouseV") ? _pointerPosition.y : _pointerPosition.x);
		return true;
	}
	if (ref.equalsIgnoreCase("mouseLoc")) {
		value = Common::String::format("%d,%d", _pointerPosition.x, _pointerPosition.y);
		return true;
	}
	if (ref.equalsIgnoreCase("mouseControl")) {
		const int target = hitControl(_pointerPosition);
		const uint layer = target < 0 ? 0 : controlLayer(&_currentStack->controls[target]);
		value = layer ? Common::String::format("control %u", layer) : Common::String();
		return true;
	}
	if (ref.equalsIgnoreCase("number of this card")) {
		value = Common::String::format("%u", _currentCard + 1);
		return true;
	}
	if (ref.equalsIgnoreCase("pendingMessages")) {
		value.clear();
		for (const PendingMessage &pending : _pending) {
			if (!value.empty())
				value += '\n';
			value += Common::String::format("%u,%u,%s", pending.id, pending.deadline, pending.message.c_str());
		}
		return true;
	}
	if (ref.equalsIgnoreCase("volumes")) {
		value = "D:";
		return true;
	}
	if (ref.equalsIgnoreCase("ticks")) {
		value = Common::String::format("%u", scriptTicks());
		return true;
	}
	if (ref.equalsIgnoreCase("altKey")) {
		value = (_probeAltKey || (_system.getEventManager()->getModifierState() & Common::KBD_ALT)) ? "down" : "up";
		return true;
	}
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
	if (!resolveProperty(script, ref, property, object, control))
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
	if (control && property.equalsIgnoreCase("menuHistory") && isMenuButton(*control)) {
		value = Common::String::format("%u", _menuHistory);
		return true;
	}
	if (control && property.equalsIgnoreCase("layer")) {
		value = Common::String::format("%u", controlLayer(control));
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
	if (property.equalsIgnoreCase("rect") || property.equalsIgnoreCase("rectangle")) {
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
		if (property.equalsIgnoreCase("currentTime")) {
			const PlayerPlayback *player = playback(*control);
			// The Pot lift waits for the ambience while its covering sound plays.
			// Use the cover's clock if the ambience is silent and cannot advance.
			if (control->object.name.equalsIgnoreCase("ambience") && !control->playing &&
			    control->currentTime <= 130 && activeCard() == "potLiftInternalFloor") {
				Common::String effectProperty;
				ObjectHeader *effectObject;
				ControlRecord *effect;
				if (resolveProperty(script, "currentTime of player \"tempSound\"", effectProperty, effectObject, effect) &&
				    effect && effect->mediaPath.hasSuffixIgnoreCase("/potLiftMechanics.mov")) {
					player = playback(*effect);
				}
			}
			value = Common::String::format("%u", player ? player->position() : control->currentTime);
			return true;
		}
		if (property.equalsIgnoreCase("paused")) {
			value = control->playing ? "false" : "true";
			return true;
		}
	}
	if (property.equalsIgnoreCase("text") && control &&
	    (control->kind == ControlKind::Button || control->kind == ControlKind::Field)) {
		value = control->kind == ControlKind::Button ? control->menuText : control->fieldText;
		return true;
	}
	return false;
}

bool BootstrapHost::setProperty(uint script, const Common::String &ref, const Common::String &value) {
	Common::String property;
	ObjectHeader *object;
	ControlRecord *control;
	if (!resolveProperty(script, ref, property, object, control))
		return false;

	if (object && property.equalsIgnoreCase("name")) {
		object->name = value;
		return true;
	}
	if (object && (property.equalsIgnoreCase("rect") || property.equalsIgnoreCase("rectangle"))) {
		int rect[4];
		if (!parseCoordinates(value, rect, ARRAYSIZE(rect)) || rect[0] > rect[2] || rect[1] > rect[3])
			return false;
		object->bounds = Common::Rect(rect[0], rect[1], rect[2], rect[3]);
		return true;
	}
	if (object && (property.equalsIgnoreCase("loc") || property.equalsIgnoreCase("location"))) {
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
	if (control && property.equalsIgnoreCase("text") &&
	    (control->kind == ControlKind::Button || control->kind == ControlKind::Field)) {
		(control->kind == ControlKind::Button ? control->menuText : control->fieldText) = value;
		return true;
	}
	if (control) {
		if (property.equalsIgnoreCase("blendLevel")) {
			int blend;
			if (!parseCoordinate(value, blend) || blend < 0 || blend > 100)
				return false;
			control->blendLevel = blend;
			return true;
		}
		if (property.equalsIgnoreCase("filename") &&
		    (control->kind == ControlKind::Image || control->kind == ControlKind::Player)) {
			if (_skippedTemporaryMovie && control->kind == ControlKind::Image &&
			    control->object.name.equalsIgnoreCase("subtitles") && !value.empty())
				return true;
			if (control->kind == ControlKind::Player) {
				resetPlayer(*control);
				control->currentTime = 0;
			} else {
				replaceStoppedMovieWithImage(*control, value);
			}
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
		if (control->kind == ControlKind::Player && property.equalsIgnoreCase("looping")) {
			if (!value.equalsIgnoreCase("true") && !value.equalsIgnoreCase("false"))
				return false;
			control->looping = value.equalsIgnoreCase("true");
			return true;
		}
		if (control->kind == ControlKind::Player && (property.equalsIgnoreCase("currentTime") ||
		    property.equalsIgnoreCase("startTime") || property.equalsIgnoreCase("endTime"))) {
			char *end;
			const unsigned long ticks = strtoul(value.c_str(), &end, 10);
			if (end == value.c_str() || *end != 0 || value.hasPrefix("-") || ticks > 0x7ffffffful)
				return false;
			if (property.equalsIgnoreCase("startTime"))
				control->startTime = ticks;
			else if (property.equalsIgnoreCase("endTime"))
				control->endTime = ticks;
			else
				control->currentTime = ticks;
			return true;
		}
		if (control->kind == ControlKind::Player && property.equalsIgnoreCase("playSelection")) {
			if (!value.equalsIgnoreCase("true") && !value.equalsIgnoreCase("false"))
				return false;
			control->playSelection = value.equalsIgnoreCase("true");
			return true;
		}
		if (control->kind == ControlKind::Player && property.equalsIgnoreCase("playLoudness")) {
			int volume;
			if (!parseCoordinate(value, volume) || volume < 0 || volume > 100)
				return false;
			control->playLoudness = volume;
			if (PlayerPlayback *player = playback(*control))
				player->updateVolume();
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
		"lockErrorDialogs", "syncRate", "decorations", "backgroundColor", "resizable", "defaultFolder",
		"dontUseQTEffects", "screenGamma", "effectRate", "backDrop", "allowInterrupts", "defaultCursor", "cursor", "style"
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
	if (!path.hasPrefixIgnoreCase(prefix)) {
		// In the guest's optical drive namespace the selected DVD root is D:.
		prefix = "D:/";
		if (!path.hasPrefixIgnoreCase(prefix))
			return false;
	}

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

static bool isDvdLanguage(const Common::String &value) {
	return value == "E" || value == "F" || value == "S" || value == "I";
}

bool BootstrapHost::isLanguageFile(const Common::String &path) const {
	return path.equalsIgnoreCase(_projector.getParent().getChild("language.txt").getPath().toString('/'));
}

bool BootstrapHost::pathExists(const Common::String &path, bool directory, bool &exists) {
	if (!directory && isLanguageFile(path) && isDvdLanguage(ConfMan.get("alida_subtitles"))) {
		exists = true;
		return true;
	}

	Common::FSNode node;
	exists = resourceNode(path, node) && node.exists() && (directory == node.isDirectory());
	return true;
}

// Save scripts use a virtual filename. Only the save system supplies its streams.
static const char kSaveScriptPath[] = "scummvm-slot.ali";

bool BootstrapHost::canLoadGame() const {
	return _openedCard && !_dispatchDepth && _currentStack == &_mainStack;
}

bool BootstrapHost::canSaveGame() const {
	return canLoadGame() && _runtime.global("noMenus") == "0";
}

static const uint32 kSnapshotMagic = MKTAG('A', 'L', 'I', 'S');
static const uint32 kMaximumSnapshotSize = 8 * 1024 * 1024;

static bool syncSaveString(Common::Serializer &serializer, Common::String &value) {
	uint32 length = value.size();
	serializer.syncAsUint32LE(length);
	if (length > 1024 * 1024)
		return false;
	if (serializer.isLoading()) {
		Common::Array<byte> bytes(length);
		if (length)
			serializer.syncBytes(bytes.data(), length);
		value = length ? Common::String(reinterpret_cast<const char *>(bytes.data()), length) : Common::String();
	} else if (length) {
		serializer.syncBytes(reinterpret_cast<byte *>(value.begin()), length);
	}
	return !serializer.err();
}

static bool syncSaveMap(Common::Serializer &serializer, Common::StringMap &map) {
	uint32 count = map.size();
	serializer.syncAsUint32LE(count);
	if (count > 8192)
		return false;
	if (serializer.isLoading()) {
		for (uint32 i = 0; i < count; ++i) {
			Common::String key, value;
			if (!syncSaveString(serializer, key) || !syncSaveString(serializer, value) ||
			    key.size() > 4096 || map.contains(key))
				return false;
			map[key] = value;
		}
	} else {
		for (const auto &entry : map) {
			Common::String key = entry._key;
			Common::String value = entry._value;
			if (!syncSaveString(serializer, key) || !syncSaveString(serializer, value))
				return false;
		}
	}
	return !serializer.err();
}

static bool syncSaveObject(Common::Serializer &serializer, ObjectHeader &object) {
	serializer.syncAsUint32LE(object.flags);
	serializer.syncAsUint16LE(object.extraFlags);
	serializer.syncAsSint16LE(object.bounds.left);
	serializer.syncAsSint16LE(object.bounds.top);
	serializer.syncAsSint16LE(object.bounds.right);
	serializer.syncAsSint16LE(object.bounds.bottom);
	return !serializer.err() && object.bounds.left <= object.bounds.right && object.bounds.top <= object.bounds.bottom;
}

uint32 BootstrapHost::scriptTicks() const {
	return uint32(uint64(_system.getMillis()) * 60 / 1000) + _tickOffset;
}

StackData &BootstrapHost::snapshotStack(uint index) {
	return index == 0 ? _mainStack : _substacks[index - 1];
}

uint BootstrapHost::snapshotStackIndex(const StackData *stack) const {
	if (stack == &_mainStack)
		return 0;
	for (uint i = 0; i < _substacks.size(); ++i) {
		if (stack == &_substacks[i])
			return i + 1;
	}
	return _substacks.size() + 1;
}

const ObjectHeader *BootstrapHost::snapshotObject(const StackData &stack, uint index) {
	if (!index)
		return &stack.header.object;
	--index;
	if (index < stack.cards.size())
		return &stack.cards[index].object;
	index -= stack.cards.size();
	return index < stack.controls.size() ? &stack.controls[index].object : nullptr;
}

bool BootstrapHost::validLocation(const SavedLocation &location) const {
	if (location.stack > _substacks.size())
		return false;
	const StackData &stack = location.stack == 0 ? _mainStack : _substacks[location.stack - 1];
	return location.card < stack.cards.size();
}

bool BootstrapHost::captureSnapshot(SessionSnapshot &state) const {
	state.dvdRoot = _root.getPath().toString('/');
	state.settings = _settings;
	state.registry = _registry;
	state.globals = _runtime.globals();
	state.delimiter = _runtime.itemDelimiter();
	state.location = {snapshotStackIndex(_currentStack), _currentCard};
	state.ticks = scriptTicks();
	state.randomSeed = _randomSource.getSeed();
	state.loudness = _playLoudness;
	state.nextEvent = _nextPendingId;
	state.stacks.push_back(_mainStack);
	for (const StackData &stack : _substacks)
		state.stacks.push_back(stack);
	for (uint i = 0; i < state.stacks.size(); ++i) {
		const StackData &original = i == 0 ? _mainStack : _substacks[i - 1];
		for (uint j = 0; j < original.controls.size(); ++j) {
			if (original.controls[j].playing) {
				const PlayerPlayback *player = playback(original.controls[j]);
				if (player)
					state.stacks[i].controls[j].currentTime = player->position();
			}
		}
	}
	for (const StackPosition &entry : _stackHistory)
		state.history.push_back(SavedLocation(snapshotStackIndex(entry.stack), entry.card));
	const uint32 now = _system.getMillis();
	for (const PendingMessage &pending : _pending) {
		SavedEvent event;
		event.location = {snapshotStackIndex(pending.position.stack), pending.position.card};
		if (!validLocation(event.location))
			return false;
		event.remaining = MAX<int32>(0, int32(pending.deadline - now));
		event.id = pending.id;
		event.message = pending.message;
		const StackData &stack = *pending.position.stack;
		const uint count = 1 + stack.cards.size() + stack.controls.size();
		for (uint script : pending.path) {
			const ObjectHeader *object = scriptObject(script);
			uint index = 0;
			while (index < count && snapshotObject(stack, index) != object)
				++index;
			if (index == count)
				return false;
			event.objectIndexes.push_back(index);
		}
		state.events.push_back(event);
	}
	return true;
}

bool BootstrapHost::syncSnapshot(Common::Serializer &serializer, SessionSnapshot &state) {
	if (!syncSaveString(serializer, state.dvdRoot) || !syncSaveString(serializer, state.delimiter))
		return false;
	serializer.syncAsUint32LE(state.location.stack);
	serializer.syncAsUint32LE(state.location.card);
	serializer.syncAsUint32LE(state.nextEvent);
	serializer.syncAsUint32LE(state.ticks);
	serializer.syncAsUint32LE(state.randomSeed);
	serializer.syncAsUint16LE(state.loudness);
	if (!state.nextEvent || state.loudness > 100 || state.delimiter.size() != 1 ||
	    !syncSaveMap(serializer, state.settings) || !syncSaveMap(serializer, state.registry) ||
	    !syncSaveMap(serializer, state.globals))
		return false;

	uint32 stacks = state.stacks.size();
	serializer.syncAsUint32LE(stacks);
	if (stacks != state.stacks.size())
		return false;
	for (StackData &stack : state.stacks) {
		uint32 cards = stack.cards.size();
		uint32 controls = stack.controls.size();
		serializer.syncAsUint32LE(cards);
		serializer.syncAsUint32LE(controls);
		if (cards != stack.cards.size() || controls != stack.controls.size() ||
		    !syncSaveObject(serializer, stack.header.object))
			return false;
		for (CardRecord &card : stack.cards) {
			if (!syncSaveObject(serializer, card.object))
				return false;
		}
		for (ControlRecord &control : stack.controls) {
			if (!syncSaveObject(serializer, control.object))
				return false;
			if (!syncSaveString(serializer, control.mediaPath) || !syncSaveString(serializer, control.menuText) ||
			    !syncSaveString(serializer, control.fieldText))
				return false;
			if (control.kind == ControlKind::Player) {
				serializer.syncAsByte(control.playing);
				serializer.syncAsByte(control.looping);
				serializer.syncAsByte(control.playSelection);
				serializer.syncAsUint16LE(control.playLoudness);
				serializer.syncAsUint32LE(control.currentTime);
				serializer.syncAsUint32LE(control.startTime);
				serializer.syncAsUint32LE(control.endTime);
				if (control.playLoudness > 100)
					return false;
			}
			serializer.syncAsByte(control.blendLevel);
			if (control.blendLevel > 100)
				return false;
		}
	}

	uint32 historyCount = state.history.size();
	serializer.syncAsUint32LE(historyCount);
	if (historyCount > 64)
		return false;
	state.history.resize(historyCount);
	for (SavedLocation &entry : state.history) {
		serializer.syncAsUint32LE(entry.stack);
		serializer.syncAsUint32LE(entry.card);
	}

	uint32 pendingCount = state.events.size();
	serializer.syncAsUint32LE(pendingCount);
	if (pendingCount > 8192)
		return false;
	state.events.resize(pendingCount);
	for (SavedEvent &event : state.events) {
		serializer.syncAsUint32LE(event.location.stack);
		serializer.syncAsUint32LE(event.location.card);
		serializer.syncAsUint32LE(event.remaining);
		serializer.syncAsUint32LE(event.id);
		if (!syncSaveString(serializer, event.message))
			return false;
		uint32 pathSize = event.objectIndexes.size();
		serializer.syncAsUint32LE(pathSize);
		if (!pathSize || pathSize > 64 || event.message.empty() || event.id >= state.nextEvent ||
		    event.remaining > 24U * 60 * 60 * 1000)
			return false;
		event.objectIndexes.resize(pathSize);
		for (uint32 &index : event.objectIndexes)
			serializer.syncAsUint32LE(index);
	}
	return !serializer.err();
}

bool BootstrapHost::restoreSnapshot(SessionSnapshot &state, ScriptError &error) {
	if (state.location.stack != 0 || !validLocation(state.location))
		return false;
	Common::Array<StackPosition> history;
	for (const SavedLocation &entry : state.history) {
		if (!validLocation(entry))
			return false;
		history.push_back(StackPosition(&snapshotStack(entry.stack), entry.card));
	}
	Common::Array<PendingMessage> pending;
	const uint32 now = _system.getMillis();
	for (const SavedEvent &event : state.events) {
		if (!validLocation(event.location))
			return false;
		StackData &stack = snapshotStack(event.location.stack);
		Common::Array<uint> path;
		for (uint index : event.objectIndexes) {
			const ObjectHeader *object = snapshotObject(stack, index);
			uint script;
			if (!object || !scriptId(*object, script))
				return false;
			path.push_back(script);
		}
		pending.push_back({now + event.remaining, event.id, {&stack, event.location.card}, path, event.message});
	}

	Common::String previousRoot = state.dvdRoot;
	const Common::String currentRoot = _root.getPath().toString('/');
	if (!previousRoot.hasSuffix("/"))
		previousRoot += '/';
	const auto rebasePath = [&](Common::String &value) {
		if (previousRoot != "/" && state.dvdRoot != currentRoot && value.hasPrefixIgnoreCase(previousRoot))
			value = currentRoot + (currentRoot.hasSuffix("/") ? "" : "/") + value.substr(previousRoot.size());
	};
	for (auto &entry : state.globals)
		rebasePath(entry._value);
	for (auto &entry : state.settings)
		rebasePath(entry._value);

	_players.clear();
	for (uint i = 0; i < state.stacks.size(); ++i) {
		StackData &destination = snapshotStack(i);
		StackData &saved = state.stacks[i];
		destination.header.object = saved.header.object;
		for (uint j = 0; j < destination.cards.size(); ++j)
			destination.cards[j].object = saved.cards[j].object;
		for (uint j = 0; j < destination.controls.size(); ++j) {
			ControlRecord &control = destination.controls[j];
			control = saved.controls[j];
			rebasePath(control.mediaPath);
		}
	}

	_stackHistory = history;
	_currentStack = &_mainStack;
	_currentCard = state.location.card;
	_messagePosition = {_currentStack, _currentCard};
	_pending = pending;
	_nextPendingId = state.nextEvent;
	_tickOffset = state.ticks - uint32(uint64(now) * 60 / 1000);
	_settings = state.settings;
	_registry = state.registry;
	_runtime.restoreState(state.globals, state.delimiter);
	if (_runtime.global("mD").empty())
		_runtime.setGlobal("mD", "0");
	_randomSource.setSeed(state.randomSeed);
	_playLoudness = state.loudness;
	_queuedInput.clear();
	_openedCard = true;
	for (uint i = 0; i < state.stacks.size(); ++i) {
		for (ControlRecord &control : snapshotStack(i).controls) {
			if (control.playing && !startPlayer(control, true))
				warning("Alida: could not resume player %s from the save", control.object.name.c_str());
		}
	}
	_settings["lockScreen"] = "false";
	return refreshFrame(error);
}

bool BootstrapHost::saveExactGame(Common::WriteStream &stream, ScriptError &error) {
	SessionSnapshot state;
	Common::MemoryWriteStreamDynamic data(DisposeAfterUse::YES);
	Common::Serializer serializer(nullptr, &data);
	if (!captureSnapshot(state) || !serializer.syncVersion(1) ||
	    !syncSnapshot(serializer, state) || data.size() > kMaximumSnapshotSize) {
		error.message = "Could not capture the current Alida scene";
		return false;
	}
	stream.writeUint32BE(kSnapshotMagic);
	stream.writeUint32LE(data.size());
	if (stream.write(data.getData(), data.size()) != data.size() || stream.err())
		return false;
	debug(1, "Alida: wrote %u bytes for an exact scene save", (uint)data.size() + 8);
	return true;
}

bool BootstrapHost::loadExactGame(Common::SeekableReadStream &stream, ScriptError &error) {
	const uint32 size = stream.readUint32LE();
	if (!size || size > kMaximumSnapshotSize || size > stream.size() - stream.pos()) {
		error.message = "The Alida scene save has an invalid size";
		return false;
	}
	Common::Array<byte> bytes(size);
	if (stream.read(bytes.data(), size) != size) {
		error.message = "The Alida scene save is truncated";
		return false;
	}
	Common::MemoryReadStream data(bytes.data(), size);
	Common::Serializer serializer(&data, nullptr);
	SessionSnapshot state;
	state.stacks.push_back(_mainStack);
	for (const StackData &stack : _substacks)
		state.stacks.push_back(stack);
	if (!serializer.syncVersion(1) || serializer.getVersion() != 1) {
		error.message = "The Alida scene save has an unsupported version";
		return false;
	}
	if (!syncSnapshot(serializer, state) || data.eos() || data.pos() != data.size()) {
		error.message = Common::String::format("The Alida scene save has invalid state at byte %lld", (long long)data.pos());
		return false;
	}
	if (!restoreSnapshot(state, error)) {
		if (error.message.empty())
			error.message = "The Alida scene save has invalid card or message references";
		return false;
	}
	return true;
}

bool BootstrapHost::saveGame(Common::WriteStream &stream, ScriptError &error) {
	return _legacyVerificationSave ? saveOriginalGame(stream, error) : saveExactGame(stream, error);
}

bool BootstrapHost::loadGame(Common::SeekableReadStream &stream, ScriptError &error) {
	const int64 offset = stream.pos();
	if (stream.readUint32BE() == kSnapshotMagic)
		return loadExactGame(stream, error);
	return stream.seek(offset) && loadOriginalGame(stream, error);
}

bool BootstrapHost::saveOriginalGame(Common::WriteStream &stream, ScriptError &error) {
	_saveOutput = &stream;
	const bool ok = cardMessage("sFileWrite");
	_saveOutput = nullptr;
	if (!ok)
		error = _eventError;
	const bool incomplete = _saveFileOpen;
	_saveFileOpen = false;
	if (!ok || incomplete || stream.err())
		return false;
	debug(1, "Alida: wrote the original save script payload");
	return true;
}

bool BootstrapHost::loadOriginalGame(Common::SeekableReadStream &stream, ScriptError &error) {
	_saveInput = &stream;
	_saveFileOpen = true;
	Common::String payload;
	const bool valid = readFileLines(kSaveScriptPath, 182, payload) && payload.hasPrefix("tailpiece\n");
	_saveFileOpen = false;
	if (!valid) {
		_saveInput = nullptr;
		error.message = "The save is not a complete Alida DVD save";
		return false;
	}

	Common::MemoryReadStream data(reinterpret_cast<const byte *>(payload.c_str()), payload.size());
	_saveInput = &data;
	_runtime.setGlobal("sFile", kSaveScriptPath);
	const bool ok = cardMessage("sFileLoad");
	_saveInput = nullptr;
	if (!ok)
		error = _eventError;
	const bool incomplete = _saveFileOpen;
	_saveFileOpen = false;
	return ok && !incomplete && !stream.err();
}

bool BootstrapHost::askFile(const Common::String &prompt, Common::String &path) {
	if (!_saveOutput)
		return false;
	path = kSaveScriptPath;
	return true;
}

bool BootstrapHost::writeFile(const Common::String &path, const Common::String &value) {
	if (_writingLanguage && _openPath.equalsIgnoreCase(path) && isDvdLanguage(value)) {
		ConfMan.set("alida_subtitles", value);
		ConfMan.flushToDisk();
		return true;
	}
	return _saveOutput && _saveFileOpen && path == kSaveScriptPath &&
	       _saveOutput->write(value.c_str(), value.size()) == value.size();
}

bool BootstrapHost::readFileLines(const Common::String &path, uint count, Common::String &value) {
	if (!_saveInput || !_saveFileOpen || path != kSaveScriptPath)
		return false;

	value.clear();
	while (count) {
		if (_saveInput->pos() >= _saveInput->size() || value.size() == 1048576)
			return false;
		const byte next = _saveInput->readByte();
		if (_saveInput->err() || next == 0)
			return false;
		if (next == '\r' || next == '\n') {
			if (next == '\r' && _saveInput->pos() < _saveInput->size()) {
				const int64 position = _saveInput->pos();
				if (_saveInput->readByte() != '\n' && !_saveInput->seek(position))
					return false;
			}
			value += '\n';
			--count;
		} else {
			value += char(next);
		}
	}
	return true;
}

bool BootstrapHost::openFile(const Common::String &path, bool open, bool write) {
	if ((_saveInput || _saveOutput) && path == kSaveScriptPath) {
		if (_saveFileOpen == open)
			return false;
		_saveFileOpen = open;
		return true;
	}
	if (!open) {
		if (_openPath.empty() || !_openPath.equalsIgnoreCase(path))
			return false;
		_file.reset();
		_openPath.clear();
		_writingLanguage = false;
		return true;
	}
	if (!_openPath.empty())
		return false;

	if (isLanguageFile(path)) {
		if (write) {
			_openPath = path;
			_writingLanguage = true;
			return true;
		}
		const Common::String preference = ConfMan.get("alida_subtitles");
		if (isDvdLanguage(preference)) {
			_languageByte = preference.firstChar();
			_file.reset(new Common::MemoryReadStream(&_languageByte, 1));
			_openPath = path;
			return true;
		}
	}
	if (write)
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
	if (name.equalsIgnoreCase("random") && arguments.size() == 1) {
		char *end;
		const char *number = arguments[0].c_str();
		const long limit = strtol(number, &end, 10);
		if (end == number || *end != 0 || limit < 1 || limit > 0x7fffffffL)
			return false;
		value = Common::String::format("%u", _randomSource.getRandomNumber(limit - 1) + 1);
		return true;
	}
	if (name.equalsIgnoreCase("exists") && arguments.size() == 1) {
		Common::String property;
		ObjectHeader *object;
		ControlRecord *control;
		value = resolveProperty(script, "state of " + arguments[0], property, object, control) && object ? "true" : "false";
		return true;
	}
	if (name.equalsIgnoreCase("within") && arguments.size() == 2 && arguments[0].equalsIgnoreCase("me")) {
		const ObjectHeader *object = scriptObject(script);
		int point[2];
		if (!object || !parseCoordinates(arguments[1], point, ARRAYSIZE(point)))
			return false;
		const ControlRecord *control = scriptControl(script);
		const Common::Point position(point[0], point[1]);
		value = (control ? control->contains(position) : object->bounds.contains(position)) ? "true" : "false";
		return true;
	}
	if (name.equalsIgnoreCase("flushEvents") && arguments.size() == 1 &&
	    (arguments[0].equalsIgnoreCase("all") || arguments[0].equalsIgnoreCase("mouseUp"))) {
		pumpWaitEvents();
		if (arguments[0].equalsIgnoreCase("all")) {
			_queuedInput.clear();
		} else {
			for (uint i = _queuedInput.size(); i > 0; --i) {
				if (_queuedInput[i - 1].type == Common::EVENT_LBUTTONUP ||
				    _queuedInput[i - 1].type == Common::EVENT_RBUTTONUP)
					_queuedInput.remove_at(i - 1);
			}
		}
		value.clear();
		return true;
	}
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

bool BootstrapHost::bypassWaitUntil(const Common::String &condition) const {
	// The DVD advances the JPEG subtitle cues using elapsed script ticks.
	return _skippedTemporaryMovie && condition.hasPrefixIgnoreCase("the ticks - sTicks > item subIndex of ");
}

bool BootstrapHost::waitTicks(uint ticks) {
	const uint32 deadline = _system.getMillis() + milliseconds(ticks);
	bool dirty = true;
	do {
		dirty = updatePlayers() || dirty;
		if (dirty && !refreshFrame(_eventError))
			return false;
		dirty = false;
		if (pumpWaitEvents())
			presentCursor();
		if (_quit || _system.getEventManager()->shouldQuit())
			return false;

		const int32 remaining = deadline - _system.getMillis();
		if (remaining <= 0)
			return true;
		_system.delayMillis(MIN<int32>(remaining, 10));
	} while (true);
}

PlayerPlayback *BootstrapHost::playback(const ControlRecord &control) const {
	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		if (&player->control() == &control)
			return player.get();
	}
	return nullptr;
}

bool BootstrapHost::startPlayer(ControlRecord &control, bool restoring) {
	Common::FSNode file;
	if (!resourceNode(control.mediaPath, file) || !file.exists() || file.isDirectory())
		return false;

	PlayerPlayback *player = playback(control);
	if (!player) {
		Common::SharedPtr<PlayerPlayback> created(new PlayerPlayback(*_system.getMixer(), control));
		player = created.get();
		_players.push_back(created);
	}
	if (!player->start(file, restoring))
		return false;
	if (control.object.name.equalsIgnoreCase("tempMovie"))
		_skippedTemporaryMovie = false;
	return true;
}

void BootstrapHost::resetPlayer(ControlRecord &control) {
	for (uint i = 0; i < _players.size(); ++i) {
		if (&_players[i]->control() == &control) {
			_players.remove_at(i);
			return;
		}
	}
	control.playing = false;
}

void BootstrapHost::discardStoppedVideoFrames() {
	// Shared players keep their last decoded picture on the outgoing card.
	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		if (!player->control().playing)
			player->discardFrame();
	}
}

void BootstrapHost::replaceStoppedMovieWithImage(const ControlRecord &image, const Common::String &filename) {
	if (image.parentIndex >= 0 || !(image.object.flags & (1u << 11)) ||
	    image.object.name.equalsIgnoreCase("subtitles"))
		return;
	const Common::Array<uint32> &layers = _currentStack->cards[_currentCard].controlIds;
	if (Common::find(layers.begin(), layers.end(), image.object.id) == layers.end())
		return;

	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		const ControlRecord &control = player->control();
		if (control.playing || !player->frame())
			continue;
		const bool replacesWater = control.object.name.equalsIgnoreCase("waterMovie") &&
		                           image.object.name.equalsIgnoreCase("rct") && !filename.empty() &&
		                           !image.mediaPath.equalsIgnoreCase(filename);
		if (!replacesWater && !control.object.name.equalsIgnoreCase("tempMovie"))
			continue;
		Common::Rect covered = control.object.bounds;
		const Common::Rect &stackBounds = _currentStack->header.object.bounds;
		covered.clip(stackBounds.width(), stackBounds.height());
		// The stopped frame stays useful until a new still covers its rectangle.
		if (image.object.bounds.contains(covered))
			player->discardFrame();
	}
}

bool BootstrapHost::updatePlayers() {
	bool dirty = false;
	for (const Common::SharedPtr<PlayerPlayback> &player : _players)
		dirty = player->update() || dirty;
	return dirty;
}

bool BootstrapHost::consumeMovieClick(const Common::Event &event) {
	if (event.type == Common::EVENT_LBUTTONUP && _eatSkipRelease) {
		_eatSkipRelease = false;
		return true;
	}
	if (event.type != Common::EVENT_LBUTTONDOWN)
		return false;
	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		if (player->control().object.name.equalsIgnoreCase("tempMovie") && player->skipMovie()) {
			_skippedTemporaryMovie = true;
			_eatSkipRelease = true;
			return true;
		}
	}
	return false;
}

void BootstrapHost::playMangroveTransition() {
	if (!_frame || !ConfMan.hasKey("alida_mangroves_transition"))
		return;
	const Common::FSNode file(ConfMan.getPath("alida_mangroves_transition"));
	if (!file.exists() || file.isDirectory())
		return;

	ControlRecord control;
	control.object.name = "mangrovesTransition";
	control.kind = ControlKind::Player;
	control.mediaPath = file.getPath().toString('/');
	PlayerPlayback movie(*_system.getMixer(), control);
	if (!movie.start(file))
		return;

	uint frames = 0;
	while (control.playing && !_quit) {
		if (movie.update()) {
			const Graphics::Surface &picture = *movie.frame();
			_frame->blitFrom(picture, Common::Rect(picture.w, picture.h), Common::Rect(_frame->w, _frame->h));
			presentFrame(*_frame);
			if (++frames == 1 && debugChannelSet(-1, kDebugVerifyMovieSkip)) {
				Common::Event click;
				click.mouse = _pointerPosition;
				click.type = Common::EVENT_LBUTTONDOWN;
				_system.getEventManager()->pushEvent(click);
				click.type = Common::EVENT_LBUTTONUP;
				_system.getEventManager()->pushEvent(click);
			}
		}
		if (pumpWaitEvents(&movie))
			presentCursor();
		_system.delayMillis(5);
	}
	debug(1, "Alida: showed %u frames of the custom Mangrove walk", frames);
}

bool BootstrapHost::pumpWaitEvents(PlayerPlayback *transition) {
	bool pointerMoved = false;
	Common::Event event;
	while (_system.getEventManager()->pollEvent(event)) {
		if (event.type == Common::EVENT_QUIT || event.type == Common::EVENT_RETURN_TO_LAUNCHER) {
			_quit = true;
			continue;
		}
		if (event.type == Common::EVENT_MOUSEMOVE || event.type == Common::EVENT_LBUTTONDOWN ||
		    event.type == Common::EVENT_LBUTTONUP) {
			pointerMoved = pointerMoved || event.type == Common::EVENT_MOUSEMOVE || _pointerPosition != event.mouse;
			_pointerPosition = event.mouse;
		}
		if (transition && event.type == Common::EVENT_LBUTTONDOWN && transition->skipMovie()) {
			_eatSkipRelease = true;
			continue;
		}
		if (consumeMovieClick(event))
			continue;
		if (event.type == Common::EVENT_MOUSEMOVE && !_queuedInput.empty() &&
		    _queuedInput.back().type == Common::EVENT_MOUSEMOVE)
			_queuedInput.back() = event;
		else
			_queuedInput.push_back(event);
	}
	return pointerMoved;
}

bool BootstrapHost::nextEvent(Common::Event &event) {
	if (_queuedInput.empty())
		return _system.getEventManager()->pollEvent(event);
	event = _queuedInput.front();
	_queuedInput.remove_at(0);
	return true;
}

bool BootstrapHost::runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) {
	if (name.equalsIgnoreCase("cancel") && arguments.size() == 1) {
		for (uint i = 0; i < _pending.size(); ++i) {
			if (Common::String::format("%u", _pending[i].id) == arguments[0]) {
				_pending.remove_at(i);
				break;
			}
		}
		return true;
	}
	if (name.equalsIgnoreCase("go") && arguments.size() == 1)
		return go(arguments[0]);
	if (name.equalsIgnoreCase("close") && arguments.size() == 1)
		return closeStack(arguments[0]);
	if (name.equalsIgnoreCase("closeStack") && arguments.empty())
		return closeStack("this stack");
	if (name.equalsIgnoreCase("quit") && arguments.empty()) {
		_quit = true;
		return true;
	}
	if (name.equalsIgnoreCase("unlock") && arguments.size() == 2 && arguments[0].equalsIgnoreCase("screen")) {
		_settings["lockScreen"] = "false";
		return playVisualEffect(arguments[1]);
	}
	if ((name.equalsIgnoreCase("lock") || name.equalsIgnoreCase("unlock")) &&
	    arguments.size() == 1 && (arguments[0].equalsIgnoreCase("cursor") || arguments[0].equalsIgnoreCase("screen"))) {
		_settings[arguments[0].equalsIgnoreCase("screen") ? "lockScreen" : "lockCursor"] = name.equalsIgnoreCase("lock") ? "true" : "false";
		return true;
	}
	if (arguments.size() == 1 && (name.equalsIgnoreCase("show") ||
	    name.equalsIgnoreCase("hide") || name.equalsIgnoreCase("stop") || name.equalsIgnoreCase("start"))) {
		ControlRecord *control = nullptr;
		if (arguments[0].equalsIgnoreCase("me")) {
			control = scriptControl(script);
		} else {
			Common::String property;
			ObjectHeader *object;
			if (!resolveProperty(script, "state of " + arguments[0], property, object, control))
				return false;
		}
		if (!control)
			return false;
		if (name.equalsIgnoreCase("start"))
			return control->kind == ControlKind::Player && startPlayer(*control);
		if (name.equalsIgnoreCase("stop")) {
			if (control->kind != ControlKind::Player)
				return false;
			if (PlayerPlayback *player = playback(*control))
				player->stop();
		} else if (name.equalsIgnoreCase("hide")) {
			control->object.flags &= ~(1u << 11);
		} else {
			control->object.flags |= 1u << 11;
		}
		return true;
	}
	return false;
}

void BootstrapHost::visibleControls(Common::Array<uint> &order, int parent, bool includeVideoLayers) const {
	if (parent < 0) {
		const Common::Array<uint32> &layers = _currentStack->cards[_currentCard].controlIds;
		for (uint32 id : layers) {
			for (uint i = 0; i < _currentStack->controls.size(); ++i) {
				const ControlRecord &control = _currentStack->controls[i];
				if (control.parentIndex == -1 && control.object.id == id) {
					if (control.object.flags & (1u << 11)) {
						order.push_back(i);
						if (control.kind == ControlKind::Group)
							visibleControls(order, i, includeVideoLayers);
					} else if (includeVideoLayers && control.kind == ControlKind::Group &&
					           control.object.name.equalsIgnoreCase("ambienceGroup")) {
						// The DVD stores its native video players in this hidden group.
						visibleControls(order, i, true);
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
			visibleControls(order, i, includeVideoLayers);
	}
}

// The DVD authoring rectangles differ from the source windows of these animations.
bool mangroveWaterOrigin(const ControlRecord &control, const Graphics::Surface &image, Common::Point &origin) {
	if (!control.object.name.equalsIgnoreCase("waterMovie"))
		return false;
	const Common::String filename = Common::Path(control.mediaPath, '/').getLastComponent().toString('/');
	const char *const prefix = "mangroves";
	const char *const suffix = " wani.mov";
	if (!filename.hasPrefixIgnoreCase(prefix))
		return false;
	if (image.w == 640 && image.h == 440 && control.object.bounds.left == 0 && control.object.bounds.top == 0) {
		origin = Common::Point();
		return true;
	}
	if (!filename.hasSuffixIgnoreCase(suffix))
		return false;
	const Common::String view = filename.substr(strlen(prefix), filename.size() - strlen(prefix) - strlen(suffix));
	// Offsets in the 640 x 440 panorama, measured against the corresponding DVD stills.
	static const struct {
		const char *view;
		int16 x, y;
	} placements[] = {
		{"EntryFirst2", 286, 284},
		{"EntryFirst3", 0, 224},
		{"EntryFirst4", 0, 247},
		{"EntrySecond1", 0, 252},
		{"EntrySecond2", -1, 265},
		{"EntrySecond3", -1, 227},
		{"EntrySecond4", 0, 236},
		{"EntryThird1", 0, 240},
		{"EntryThird2", -1, 240},
		{"EntryThird3", -1, 220},
		{"EntryThird4", 0, 236},
		{"Hut1-2", 123, 234},
		{"Hut1-3", 50, 222},
		{"Hut1-4", 0, 224},
		{"Hut2-2", 124, 240},
		{"Hut2-3", 50, 234},
		{"Hut2-4", -1, 224},
		{"Hut3-2", 122, 223},
		{"Hut3-3", 51, 225},
		{"Hut3-4", 0, 242},
		{"Hut4-2", 123, 241},
		{"Hut4-3", 47, 234},
		{"Hut4-4", -1, 233},
		{"JackDoor1", 0, 229},
		{"JackDoor2", 0, 238},
		{"JackDoor4", 18, 229},
		{"WalkFirst1", 0, 235},
		{"WalkFirst2", 0, 241},
		{"WalkFirst3", -1, 224},
		{"WalkSecond1", -1, 232},
		{"WalkSecond2", 0, 243},
		{"WalkSecond3", -1, 223},
		{"WalkTwelfth1", 0, 242},
		{"WalkTwelfth2", 0, 244},
		{"WalkTwelfth3", 0, 223},
		{"WalkTwelfth4", 0, 242},
	};
	for (const auto &placement : placements) {
		if (view.equalsIgnoreCase(placement.view)) {
			origin = Common::Point(placement.x, placement.y);
			return true;
		}
	}
	return false;
}

bool BootstrapHost::drawPlayerFrame(Graphics::ManagedSurface &frame, const ControlRecord &control, bool playingOnly) const {
	if (control.kind != ControlKind::Player || control.object.bounds.isEmpty() || (playingOnly && !control.playing))
		return false;
	const PlayerPlayback *player = playback(control);
	if (!player || !player->frame())
		return false;
	const Graphics::Surface &image = *player->frame();
	Common::Point origin;
	if (mangroveWaterOrigin(control, image, origin))
		frame.blitFrom(image, origin);
	else
		frame.blitFrom(image, Common::Rect(image.w, image.h), control.object.bounds);
	return true;
}

const Image::ImageDecoder *BootstrapHost::loadImage(const ControlRecord &control, Common::SeekableReadStream &projector) {
	const int64 offset = control.mediaPath.empty() ? control.imageOffset : 0;
	for (const CachedImage &image : _imageCache) {
		if (image.path == control.mediaPath && image.offset == offset)
			return image.decoder.get();
	}

	Common::ScopedPtr<Common::SeekableReadStream> stream;
	Common::SharedPtr<Image::ImageDecoder> decoder;
	if (control.mediaPath.empty()) {
		stream.reset(new Common::SeekableSubReadStream(&projector, offset, offset + control.imageSize));
		const uint32 compression = control.object.flags & (3u << 17 | 1u << 22);
		if (compression == 2u << 17)
			decoder.reset(new Image::JPEGDecoder());
		else if (compression == 3u << 17)
			decoder.reset(new Image::PNGDecoder());
	} else {
		Common::FSNode image;
		if (resourceNode(control.mediaPath, image))
			stream.reset(image.createReadStream());
		if (control.mediaPath.hasSuffixIgnoreCase(".jpg") || control.mediaPath.hasSuffixIgnoreCase(".jpeg"))
			decoder.reset(new Image::JPEGDecoder());
		else if (control.mediaPath.hasSuffixIgnoreCase(".png"))
			decoder.reset(new Image::PNGDecoder());
	}
	if (!stream || !decoder || !decoder->loadStream(*stream) || !decoder->getSurface())
		return nullptr;

	// Keep the card layers available between frames of its overlapping movies.
	const uint maxCachedImages = 12;
	if (_imageCache.size() == maxCachedImages)
		_imageCache.remove_at(0);
	_imageCache.push_back(CachedImage{control.mediaPath, offset, decoder});
	if (control.object.name.equalsIgnoreCase("subtitles"))
		debug(1, "Alida: decoded original subtitle image '%s'",
		      Common::Path(control.mediaPath, '/').getLastComponent().toString('/').c_str());
	return decoder.get();
}

bool BootstrapHost::isMenuButton(const ControlRecord &control) const {
	return control.kind == ControlKind::Button && control.parentIndex >= 0 && !control.menuText.empty() &&
	       _currentStack->controls[control.parentIndex].object.name.equalsIgnoreCase("AlidaMenus");
}

static Common::String menuLabel(const Common::String &line) {
	if (line.hasPrefix("(-"))
		return Common::String();
	Common::String label = line.hasPrefix("!c") ? line.substr(2) : line;
	if (label.size() > 2 && label[label.size() - 2] == '/')
		label = label.substr(0, label.size() - 2);
	return label;
}

bool BootstrapHost::selectMenuItem(int target, uint line, const Common::String &label, ScriptError &error) {
	if (label.empty())
		return true;
	const ControlRecord &button = _currentStack->controls[target];
	if (button.object.id == 1037) {
		_currentStack->controls[button.parentIndex].object.flags &= ~(1u << 11);
		switch (line) {
		case 1: {
			GUI::MessageDialog confirm(_("Start a new game?"), _("Cancel"), _("New game"));
			if (confirm.runModal() == GUI::kMessageAlt) {
				if (!go("card \"StartCard\"")) {
					error = _eventError;
					return false;
				}
				return clickControl("NewGame", "mouseDown", error);
			}
			return true;
		}
		case 2:
			debugC(kDebugVerifyMenus, "Alida: original File menu opened the native load chooser");
			g_engine->loadGameDialog();
			return true;
		case 3:
			debugC(kDebugVerifyMenus, "Alida: original File menu opened the native save chooser");
			g_engine->saveGameDialog();
			return true;
		case 4: {
			Common::Event quit;
			quit.type = Common::EVENT_QUIT;
			_system.getEventManager()->pushEvent(quit);
			return true;
		}
		default:
			return true;
		}
	}

	const StackPosition position{_currentStack, _currentCard};
	Common::Array<uint> path;
	_menuHistory = line;
	if (!controlPath(position, target, path) || !dispatch(path, position, "menuPick", {label})) {
		error = _eventError;
		return false;
	}
	return true;
}

bool BootstrapHost::openMenu(int target, ScriptError &error) {
	const ControlRecord &button = _currentStack->controls[target];
	const Common::Rect bounds = button.object.bounds;
	const int overlayWidth = _system.getOverlayWidth();
	const int overlayHeight = _system.getOverlayHeight();
	GUI::Dialog anchor(0, 0, overlayWidth, overlayHeight);
	GUI::StaticTextWidget *caption = new GUI::StaticTextWidget(&anchor, 0, 0, bounds.width(), bounds.height(),
	                                                        Common::U32String(), Graphics::kTextAlignLeft);
	GUI::PopUpDialog menu(caption, Common::String(),
	                      _pointerPosition.x * overlayWidth / _frame->w, _pointerPosition.y * overlayHeight / _frame->h);
	menu.setPosition(bounds.left * overlayWidth / _frame->w, bounds.bottom * overlayHeight / _frame->h);
	menu.setPadding(8, 8);
	const Common::String text(button.menuText.c_str());
	Common::Array<Common::String> labels;
	for (uint start = 0; start < text.size();) {
		const size_t end = text.find('\n', start);
		const Common::String line = text.substr(start, end == Common::String::npos ? end : end - start);
		labels.push_back(menuLabel(line));
		const Common::String captionText = line.hasPrefix("!c") ? "* " + labels.back() : labels.back();
		menu.appendEntry(Common::U32String(captionText, Common::kWindows1252));
		if (end == Common::String::npos)
			break;
		start = end + 1;
	}
	int selected;
	{
		PauseToken pause = g_engine->pauseEngine();
		selected = menu.runModal();
	}
	return selected < 0 || uint(selected) >= labels.size() || selectMenuItem(target, selected + 1, labels[selected], error);
}

bool BootstrapHost::compose(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector,
                            uint &drawn, ScriptError &error) {
	frame.clear(frame.format.RGBToColor(0, 0, 0));
	drawn = 0;
	Common::Array<uint> order;
	visibleControls(order, -1, true);
	for (uint index : order) {
		const ControlRecord &control = _currentStack->controls[index];
		if (control.kind == ControlKind::Player) {
			if (drawPlayerFrame(frame, control, false))
				++drawn;
			continue;
		}
		if (_present && control.kind == ControlKind::Group && control.object.name.equalsIgnoreCase("AlidaMenus")) {
			frame.fillRect(control.object.bounds, frame.format.RGBToColor(235, 235, 235));
		} else if (_present && isMenuButton(control)) {
			const Graphics::Font *font = FontMan.getFontByUsage(Graphics::FontManager::kGUIFont);
			const Common::Rect &rect = control.object.bounds;
			if (font)
				font->drawString(&frame, Common::U32String(control.object.name, Common::kWindows1252),
				                 rect.left, rect.top + (rect.height() - font->getFontHeight()) / 2, rect.width(),
				                 frame.format.RGBToColor(0, 0, 0), Graphics::kTextAlignCenter);
		}
		if (control.kind != ControlKind::Image || control.object.bounds.isEmpty() || isCursorImage(control))
			continue;

		if (!drawImageLayer(frame, control, projector, drawn, error))
			return false;
	}
	return true;
}

bool BootstrapHost::drawImageLayer(Graphics::ManagedSurface &frame, const ControlRecord &control,
                                   Common::SeekableReadStream &projector, uint &drawn, ScriptError &error) {
	if (control.mediaPath.empty() && !control.imageSize)
		return true;

	const Image::ImageDecoder *decoder = loadImage(control, projector);
	if (!decoder) {
		error.message = Common::String::format("Could not decode image %s on card %s",
		                                      control.object.name.c_str(), activeCard().c_str());
		return false;
	}

	const Graphics::Surface &image = *decoder->getSurface();
	const Common::Rect source(image.w, image.h);
	if (control.blendLevel == 100)
		return true;
	if (control.blendLevel && image.format.bytesPerPixel == 3) {
		Graphics::ManagedSurface rgba;
		rgba.convertFrom(image, frame.format);
		frame.transBlitFrom(rgba, source, control.object.bounds, uint32(-1), false,
		                    (100 - control.blendLevel) * 255 / 100);
	} else if (control.blendLevel || image.format.aBits()) {
		frame.transBlitFrom(image, source, control.object.bounds, uint32(-1), false,
		                    (100 - control.blendLevel) * 255 / 100, &decoder->getPalette());
	} else {
		frame.blitFrom(image, source, control.object.bounds, &decoder->getPalette());
	}
	++drawn;
	return true;
}

bool BootstrapHost::controlPath(StackPosition position, int control, Common::Array<uint> &path) {
	while (control >= 0) {
		const ControlRecord &record = position.stack->controls[control];
		uint id;
		if (!scriptId(record.object, id))
			return false;
		path.push_back(id);
		control = record.parentIndex;
	}
	uint card, stack;
	if (!scriptId(position.stack->cards[position.card].object, card) || !scriptId(position.stack->header.object, stack))
		return false;
	path.push_back(card);
	path.push_back(stack);
	return true;
}

bool BootstrapHost::pointerMessage(int control, const Common::String &message, ScriptError &error) {
	const StackPosition position{_currentStack, _currentCard};
	Common::Array<uint> path;
	if (!controlPath(position, control, path) || !dispatch(path, position, message)) {
		error = _eventError;
		return false;
	}
	return true;
}

Common::String BootstrapHost::cursorSelection() const {
	const Common::String selection = _settings.getValOrDefault("cursor");
	return selection.empty() ? _settings.getValOrDefault("defaultCursor", "arrow") : selection;
}

bool BootstrapHost::readCursor(Common::SeekableReadStream &projector, Image::PNGDecoder &decoder,
                               Common::Point &hotspot) const {
	int id;
	if (!parseCoordinate(cursorSelection(), id) || id < 0)
		return false;

	for (const ControlRecord &control : _mainStack.controls) {
		if (control.object.id != (uint)id || !isCursorImage(control))
			continue;

		Common::SeekableSubReadStream source(&projector, control.imageOffset,
		                                     control.imageOffset + control.imageSize);
		hotspot = control.hotspot;
		return decoder.loadStream(source) && decoder.getSurface();
	}
	return false;
}

int BootstrapHost::hitControl(const Common::Point &position) const {
	Common::Array<uint> order;
	visibleControls(order, -1);
	return hitControl(position, order);
}

int BootstrapHost::hitControl(const Common::Point &position, const Common::Array<uint> &order) const {
	for (uint i = order.size(); i > 0; --i) {
		const ControlRecord &control = _currentStack->controls[order[i - 1]];
		if (!control.object.script.empty() && !(control.object.flags & (1u << 12)) &&
		    control.contains(position))
			return order[i - 1];
	}
	return -1;
}

bool BootstrapHost::findHotspot(const Common::String &name, int &target, Common::Point &point, ScriptError &error) {
	Common::Array<uint> order;
	visibleControls(order, -1);
	for (uint index : order) {
		const ObjectHeader &object = _currentStack->controls[index].object;
		if (!object.name.equalsIgnoreCase(name))
			continue;

		Common::Rect bounds = object.bounds;
		bounds.clip(Common::Rect(_frame->w, _frame->h));
		if (bounds.isEmpty())
			continue;
		const Common::Point center(bounds.left + bounds.width() / 2, bounds.top + bounds.height() / 2);
		if (hitControl(center, order) == (int)index) {
			point = center;
			target = index;
			return true;
		}

		// View-specific hotspots can cover the center of the generic movement control.
		for (int y = bounds.bottom - 1; y >= bounds.top; --y) {
			for (int x = bounds.left; x < bounds.right; ++x) {
				const Common::Point candidate(x, y);
				if (hitControl(candidate, order) == (int)index) {
					point = candidate;
					target = index;
					return true;
				}
			}
		}
	}
	error.message = Common::String::format("Cannot hit visible control %s on card %s at view %s", name.c_str(),
	                                      activeCard().c_str(), _runtime.global("spun").c_str());
	return false;
}

bool BootstrapHost::clickControl(const Common::String &name, const Common::String &message, ScriptError &error) {
	int target;
	return findHotspot(name, target, _pointerPosition, error) && pointerMessage(target, message, error);
}

bool BootstrapHost::dragControl(const Common::String &name, const Common::Point &delta, ScriptError &error) {
	int target;
	Common::Point point;
	if (!findHotspot(name, target, point, error))
		return false;

	// Use the backend's button state and let the original handler poll the move.
	Common::EventManager *events = _system.getEventManager();
	Common::Event event;
	event.type = Common::EVENT_LBUTTONDOWN;
	event.mouse = point;
	events->pushEvent(event);
	pumpWaitEvents();
	if (!(events->getButtonState() & Common::EventManager::LBUTTON)) {
		error.message = "Cannot deliver the verification mouse press";
		return false;
	}
	_queuedInput.clear();
	event.type = Common::EVENT_MOUSEMOVE;
	event.mouse += delta;
	events->pushEvent(event);
	const bool moved = pointerMessage(target, "mouseDown", error);
	event.type = Common::EVENT_LBUTTONUP;
	events->pushEvent(event);
	pumpWaitEvents();
	_queuedInput.clear();
	return moved;
}

bool BootstrapHost::followHotspots(const Common::Array<Common::String> &names, const char *destination, ScriptError &error) {
	for (const Common::String &name : names) {
		if (!clickControl(name, "mouseUp", error))
			return false;
	}
	if (activeCard().equalsIgnoreCase(destination))
		return true;
	error.message = Common::String::format("Expected card %s after the hotspot sequence, found %s", destination, activeCard().c_str());
	return false;
}

bool BootstrapHost::verifySelector(uint house, uint position, uint target, ScriptError &error) {
	while (position != target) {
		if (!clickControl(Common::String::format("pos %u", position), "mouseDown", error))
			return false;
		position = position % 5 + 1;
		const Common::String state = _runtime.global("selectors");
		if (state.size() < house || state[house - 1] != char('0' + position)) {
			error.message = Common::String::format("House %u's selector did not reach position %u", house, position);
			return false;
		}
	}
	return true;
}

bool BootstrapHost::verifySaveRoundtrip(int slot, const char *destination, ScriptError &error, bool legacy) {
	const char *const keys[] = {
		"selectors", "rod", "cab", "liteSwitchEast", "liteSwitchWest", "TFlyerPLswitch",
		"jackImagerSys1", "jackImagerSys2", "jackImagerSys3", "jackImagerSys4",
		"NEHut", "SEHut", "SWHut", "NWHut", "mTone", "fretPuzz", "TFlyerSwitch", "stone", "ball", "drum",
		"NPos", "NWPos", "WPos", "SWPos", "SPos", "rota", "gibsMillContr",
		"lightPuzz", "potCommenced", "potSys1P", "potSys2P", "potSys3P", "potSys4P",
		"budUp", "rotoct1", "rotoct2", "rotoct3", "rotoct4", "rotoct5", "rotoct6", "rotoct7", "rotoct8"
	};
	Common::Array<Common::String> saved;
	for (const char *key : keys)
		saved.push_back(_runtime.global(key));
	const bool native = ConfMan.hasKey("alida_verify_slots") && ConfMan.getBool("alida_verify_slots");
	Common::MemoryWriteStreamDynamic save(DisposeAfterUse::YES);
	if (native) {
		const Common::String path = g_engine->getSaveStateName(slot);
		if (_system.getSavefileManager()->exists(path)) {
			error.message = "A verification save slot already exists";
			return false;
		}
		_legacyVerificationSave = legacy;
		const Common::Error result = g_engine->saveGameState(slot, Common::String::format("Alida verification %d", slot));
		_legacyVerificationSave = false;
		if (result.getCode() != Common::kNoError) {
			error.message = result.getDesc();
			return false;
		}
	} else {
		if (!(legacy ? saveOriginalGame(save, error) : saveExactGame(save, error)))
			return false;
	}

	for (const char *key : keys)
		_runtime.setGlobal(key, Common::String());
	if (native) {
		const Common::Error result = g_engine->loadGameState(slot);
		if (result.getCode() != Common::kNoError) {
			error.message = result.getDesc();
			return false;
		}
	} else {
		Common::MemoryReadStream data(save.getData(), save.size());
		if (!loadGame(data, error))
			return false;
	}
	if (activeCard() != destination) {
		error.message = Common::String::format("The Alida save restored card %s instead of %s", activeCard().c_str(), destination);
		return false;
	}
	for (uint i = 0; i < ARRAYSIZE(keys); ++i) {
		if (_runtime.global(keys[i]) != saved[i]) {
			error.message = Common::String::format("The original save did not restore %s", keys[i]);
			return false;
		}
	}
	debug(1, "Alida: saved and restored '%s' with the original scripts", destination);
	return true;
}

bool BootstrapHost::verifyExactSave(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward"}, "wharfCentre", error) ||
	    !waitTicks(18) || !deliverPending() || !waitTicks(18))
		return false;

	uint script;
	Common::String waterTime, ambientTime, ambientPaused, scene;
	if (_runtime.global("spun") != "1" || !scriptId(_currentStack->cards[_currentCard].object, script) ||
	    !getProperty(script, "currentTime of player \"waterMovie\"", waterTime) ||
	    !getProperty(script, "currentTime of player \"ambience\"", ambientTime) ||
	    !getProperty(script, "paused of player \"ambience\"", ambientPaused) || ambientPaused != "false" ||
	    atoi(ambientTime.c_str()) < 50 ||
	    !getProperty(script, "filename of image \"rct\"", scene) || scene.empty() ||
	    atoi(waterTime.c_str()) < 50 || _pending.empty()) {
		error.message = "The exact save probe did not reach a view with live media and a timed message";
		return false;
	}
	const Common::String selectors = _runtime.global("selectors");
	const uint32 firstTimer = _pending.front().id;
	const int slot = 12;
	if (_system.getSavefileManager()->exists(g_engine->getSaveStateName(slot))) {
		error.message = "The exact save verification slot already exists";
		return false;
	}
	const Common::Error saved = g_engine->saveGameState(slot, "Alida exact scene verification");
	if (saved.getCode() != Common::kNoError) {
		error.message = saved.getDesc();
		return false;
	}
	if (!clickControl("left", "mouseUp", error))
		return false;
	_runtime.setGlobal("selectors", "");
	_pending.clear();

	const Common::Error loaded = g_engine->loadGameState(slot);
	if (loaded.getCode() != Common::kNoError) {
		error.message = loaded.getDesc();
		return false;
	}
	Common::String restoredTime, restoredAmbientTime, restoredScene;
	if (activeCard() != "wharfCentre" || _runtime.global("spun") != "1" ||
	    _runtime.global("selectors") != selectors || _pending.empty() || _pending.front().id != firstTimer ||
	    !getProperty(script, "filename of image \"rct\"", restoredScene) ||
	    restoredScene != scene ||
	    !getProperty(script, "currentTime of player \"waterMovie\"", restoredTime) ||
	    atoi(restoredTime.c_str()) < atoi(waterTime.c_str()) ||
	    !getProperty(script, "currentTime of player \"ambience\"", restoredAmbientTime) ||
	    !getProperty(script, "paused of player \"ambience\"", ambientPaused) || ambientPaused != "false" ||
	    atoi(restoredAmbientTime.c_str()) < atoi(ambientTime.c_str())) {
		error.message = "The exact save did not restore the view, timer or media positions";
		return false;
	}

	const byte broken[] = {'A', 'L', 'I', 'S', 16, 0, 0, 0};
	Common::MemoryReadStream invalid(broken, sizeof(broken));
	ScriptError expectedError;
	if (loadGame(invalid, expectedError) || activeCard() != "wharfCentre" || _runtime.global("spun") != "1") {
		error.message = "A truncated save changed the active view";
		return false;
	}
	debug(1, "Alida: exact save restored wharfCentre view 1, live water, ambient sound and a pending message");
	return true;
}

bool BootstrapHost::verifyNewGame(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!clickControl("NewGame", "mouseDown", error))
		return false;
	while (activeCard() == "changeCD" && !_pending.empty()) {
		_system.delayMillis(10);
		if (!deliverPending()) {
			error = _eventError;
			return false;
		}
	}
	debug(1, "Alida: new game reached card '%s'", activeCard().c_str());
	if (activeCard() != "Monitor & Sound") {
		error.message = "The new-game script did not open the setup card";
		return false;
	}
	const bool verifySaveOnly = debugChannelSet(-1, kDebugVerifySave);
	if (verifySaveOnly) {
		initDisplay(frame.w, frame.h, frame.format);
		_cursor.reset(new CursorScope());
		_present = true;
	}
	const bool skipCinematics = debugChannelSet(-1, kDebugVerifyRoute);
	if (skipCinematics)
		debug(1, "Alida: route diagnostics use the original Alt-key cinematics skips");
	class OpeningClick : public Common::EventSource {
	public:
		explicit OpeningClick(const bool &openingVisible) : _openingVisible(openingVisible) {}
		bool pollEvent(Common::Event &event) override {
			if (!_openingVisible || _emitted == 2)
				return false;
			event.type = _emitted++ ? Common::EVENT_LBUTTONUP : Common::EVENT_LBUTTONDOWN;
			event.mouse = Common::Point(320, 220);
			return true;
		}
		bool allowMapping() const override { return false; }
	private:
		const bool &_openingVisible;
		int _emitted = 0;
	} openingClick(_verifiedOpeningPicture);
	const bool verifyClickSkip = debugChannelSet(-1, kDebugVerifyMovieSkip);
	Common::EventDispatcher *dispatcher = _system.getEventManager()->getEventDispatcher();
	if (verifyClickSkip)
		dispatcher->registerSource(&openingClick, false);
	_probeAltKey = skipCinematics;
	_checkOpeningPicture = !skipCinematics;
	const bool started = clickControl("Done", "mouseDown", error);
	if (verifyClickSkip)
		dispatcher->unregisterSource(&openingClick);
	_probeAltKey = false;
	_checkOpeningPicture = false;
	if (!started)
		return false;
	if (!skipCinematics && !_verifiedOpeningPicture) {
		error.message = "The opening movie decoded but its picture was not composed on screen";
		return false;
	}
	if (verifyClickSkip && (!_skippedTemporaryMovie || _eatSkipRelease)) {
		error.message = "The opening did not consume both halves of the movie-skip click";
		return false;
	}
	debug(1, "Alida: opening sequence reached card '%s'", activeCard().c_str());
	if (activeCard() != "wharfSouth") {
		error.message = "The opening sequence did not reach the wharf card";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: composed the wharf card with %u image or video layers", drawn);
	if (_pending.empty())
		return false;
	const int32 until = _pending.front().deadline - _system.getMillis();
	if (until > 0)
		_system.delayMillis(until);
	if (!deliverPending()) {
		error = _eventError;
		return false;
	}
	debug(1, "Alida: ran the first wharf idle message");
	if (verifySaveOnly)
		return verifyWharfView(frame, projector, error) && verifySaveRoundtrip(1, "wharfSouth", error);
	if (!clickControl("left", "mouseUp", error))
		return false;
	if (_runtime.global("spun") != "20" || !compose(frame, projector, drawn, error)) {
		if (error.message.empty())
			error.message = "The wharf did not turn to view 20";
		return false;
	}
	debug(1, "Alida: turned left to wharf view 20");
	if (!clickControl("forward", "mouseUp", error))
		return false;
	if (activeCard() != "carriageTunnFirst" || _runtime.global("spun") != "10") {
		error.message = "The wharf exit did not reach the carriage tunnel";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: entered the carriage tunnel and composed %u image or video layers", drawn);
	if (!clickControl("forward", "mouseUp", error))
		return false;
	if (activeCard() != "carriageTunnSecond" || _runtime.global("spun") != "3") {
		error.message = "The tunnel did not reach its second card";
		return false;
	}
	if (!clickControl("left", "mouseUp", error) || !clickControl("forward", "mouseUp", error))
		return false;
	if (activeCard() != "carriageTunnThird" || _runtime.global("spun") != "2") {
		error.message = "The tunnel did not reach the carriage platform";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the carriage platform and composed %u image or video layers", drawn);
	if (!clickControl("forward", "mouseUp", error))
		return false;
	if (activeCard() != "onCarriageNorth" || _runtime.global("spun") != "3") {
		error.message = "The platform hotspot did not board the carriage";
		return false;
	}
	debug(1, "Alida: boarded the carriage");
	_probeAltKey = skipCinematics;
	const bool rodeCarriage = clickControl("rodSwitch", "mouseDown", error);
	_probeAltKey = false;
	if (!rodeCarriage)
		return false;
	if (activeCard() != "onCarriageNorthArrival" || _runtime.global("carriage") != "1") {
		error.message = "The carriage lever did not reach the underground arrival card";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: finished the carriage ride and composed %u image or video layers", drawn);
	if (!clickControl("right", "mouseUp", error) || !clickControl("forward", "mouseUp", error))
		return false;
	if (activeCard() != "pioneerCarriageCarriage" || _runtime.global("spun") != "4") {
		error.message = "The arrival hotspot did not leave the carriage";
		return false;
	}
	if (!followHotspots({"left", "forward", "forward"}, "P->CEntry", error))
		return false;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the Pioneer entry and composed %u image or video layers", drawn);
	if (!followHotspots({"forward", "left", "forward", "left"}, "pioneerHouse2Selctr", error))
		return false;
	if (_runtime.global("spun") != "1") {
		error.message = "The Pioneer path did not reach house 2's selector";
		return false;
	}
	if (!clickControl("pickUpRod", "mouseDown", error))
		return false;
	if (_runtime.global("rod") != "1") {
		error.message = "The Pioneer rod was not picked up";
		return false;
	}
	if (!clickControl("pickUpRod", "mouseDown", error))
		return false;
	if (_runtime.global("rod") != "0") {
		error.message = "The Pioneer rod was not put back";
		return false;
	}
	debug(1, "Alida: picked up and replaced the Pioneer rod");
	if (!clickControl("pos 1", "mouseDown", error))
		return false;
	const Common::String selectors = _runtime.global("selectors");
	if (selectors.size() < 2 || selectors[1] != '2') {
		error.message = "House 2's selector did not advance to position 2";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: advanced Pioneer house 2's selector and composed %u image or video layers", drawn);
	if (!verifyPioneerMovieReplacement(frame, projector, error) || !verifySelector(2, 2, 1, error))
		return false;
	debug(1, "Alida: cycled Pioneer house 2's selector back to position 1");
	if (!clickControl("pickUpRod", "mouseDown", error))
		return false;
	if (!followHotspots({"right", "right", "forward"}, "pioneerMainPathSecond", error) ||
	    !followHotspots({"left", "forward", "forward"}, "pioneerHouse1Selctr", error) ||
	    !clickControl("pos 1", "mouseDown", error))
		return false;
	if (_runtime.global("selectors") != "21113" || _runtime.global("rod") != "1") {
		error.message = "The two Pioneer selectors or the carried rod did not retain their values";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: set Pioneer house 1's selector and retained the rod, with %u image or video layers", drawn);
	return verifyPioneerSelectors(frame, projector, error);
}

bool BootstrapHost::verifyPioneerMovieReplacement(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector,
                                                   ScriptError &error) {
	const auto matchesStill = [&](const char *name) {
		Selector image;
		image.kind = "image";
		image.key = name;
		const int index = findControl(*_currentStack, _currentCard, -1, image);
		if (index < 0)
			return false;
		const ControlRecord &control = _currentStack->controls[index];
		const Image::ImageDecoder *still = loadImage(control, projector);
		uint drawn;
		if (!still || !compose(frame, projector, drawn, error))
			return false;
		const Graphics::Surface &source = *still->getSurface();
		const Common::Rect &bounds = control.object.bounds;
		// Sample within the rectangle of selector21.mov in both views.
		const Common::Point samples[] = {{200, 39}, {385, 125}, {215, 260}, {331, 214}};
		for (const Common::Point &point : samples) {
			byte r, g, b, actualR, actualG, actualB;
			source.format.colorToRGB(source.getPixel(point.x - bounds.left, point.y - bounds.top), r, g, b);
			frame.format.colorToRGB(frame.getPixel(point.x, point.y), actualR, actualG, actualB);
			if (r != actualR || g != actualG || b != actualB)
				return false;
		}
		return true;
	};

	if (!matchesStill("selector") ||
	    !followHotspots({"right"}, "pioneerHouse2Selctr", error) || !matchesStill("rct")) {
		if (error.message.empty())
			error.message = "A stopped selector movie still covered the Pioneer panorama";
		return false;
	}
	if (!followHotspots({"left"}, "pioneerHouse2Selctr", error) || _runtime.global("spun") != "1")
		return false;
	debug(1, "Alida: the stopped Pioneer selector movie is absent from both panoramas");
	return true;
}

bool BootstrapHost::verifyPioneerSelectors(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"left", "left", "forward"}, "pioneerMainPathFirst", error) ||
	    !followHotspots({"forward", "forward"}, "pioneerMainPathThird", error) ||
	    !followHotspots({"left", "forward", "toSelector3"}, "pioneerHouse3Selctr", error) ||
	    !verifySelector(3, 1, 4, error))
		return false;
	debug(1, "Alida: set Pioneer house 3's selector to position 4");

	if (!followHotspots({"stepBackLeft", "right", "forward"}, "pioneerMainPathFourth", error) ||
	    !followHotspots({"right", "forward", "forward"}, "pioneerHouse4Second", error) ||
	    !followHotspots({"left", "toSelector4"}, "pioneerHouse4Selctr", error) ||
	    !clickControl("boardThrow", "mouseDown", error) || !verifySelector(4, 1, 3, error))
		return false;
	if (_runtime.global("board") != "down") {
		error.message = "The Pioneer house 4 panel did not open";
		return false;
	}
	debug(1, "Alida: opened Pioneer house 4's panel and set its selector to position 3");

	if (!followHotspots({"stepBackLeft", "left", "forward", "forward"}, "pioneerMainPathFourth", error) ||
	    !followHotspots({"right", "forward", "forward", "left"}, "pioneerHouse5First", error) ||
	    !followHotspots({"forward", "down"}, "pioneerHouse5Selctr", error) ||
	    !clickControl("insertRod", "mouseUp", error) || !verifySelector(5, 3, 5, error))
		return false;
	if (_runtime.global("selectors") != "21435" || _runtime.global("rod") != "2") {
		error.message = "The five Pioneer selectors or the inserted rod did not retain the required settings";
		return false;
	}
	debug(1, "Alida: inserted the rod and set all five Pioneer selectors");

	if (!followHotspots({"left", "left", "forward", "left", "toP->G"}, "TunnP->GEntry", error))
		return false;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the gorge tunnel and composed %u image or video layers", drawn);
	const Common::Array<Common::String> tunnel = {"forward", "forward", "forward", "forward",
	                                              "forward", "forward", "forward", "forward"};
	if (!followHotspots(tunnel, "gorgeEntry", error) ||
	    !followHotspots({"forward", "forward", "forward", "forward", "left"}, "gorgeFourth", error))
		return false;
	if (_runtime.global("spun") != "21") {
		error.message = "The gorge selector is not in view";
		return false;
	}
	if (!clickControl("pos 0", "mouseDown", error))
		return false;
	if (_runtime.global("cab") != "1" || _runtime.global("spun") != "22") {
		error.message = "The five Pioneer selectors did not summon the gorge cabin";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved the Pioneer selectors and summoned the gorge cabin with %u image or video layers", drawn);
	if (!followHotspots({"forward", "forward"}, "G->BWEntry", error) ||
	    !followHotspots(tunnel, "butteWalkEntry", error))
		return false;
	if (_runtime.global("cab") != "1" || _runtime.global("spun") != "22") {
		error.message = "The open gorge crossing did not retain its state at the butte walkway";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: crossed the gorge and reached the butte walkway with %u image or video layers", drawn);
	return verifySeaForts(frame, projector, error);
}

bool BootstrapHost::verifySeaForts(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"toPath", "forward", "forward", "right", "forwardRight"}, "butteWalkFourth", error) ||
	    !followHotspots(Common::Array<Common::String>(11, "forward"), "butteWalkLast", error) ||
	    !followHotspots({"right", "forward"}, "seafortsSecond", error))
		return false;
	debug(1, "Alida: crossed the butte walkway to the sea forts");

	if (!followHotspots(Common::Array<Common::String>(5, "forward"), "seafortsFort1First", error) ||
	    !followHotspots({"forwardLeft", "forward"}, "seafortsTunnel2First", error) ||
	    !followHotspots(Common::Array<Common::String>(6, "forward"), "seafortsFort2First", error) ||
	    !followHotspots({"forward", "toSpherin", "toSpherin"}, "seafortsSpherinInteract", error))
		return false;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the Spherin and composed %u image or video layers", drawn);
	if (!clickControl("handle", "mouseDown", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: used the Spherin handle and composed %u image or video layers", drawn);
	if (!followHotspots({"leftStepBack", "leftStepBack", "right", "right", "toLadder"},
	                    "seafortsFort2LadderA", error) ||
	    !followHotspots({"up", "left", "forward"}, "seafortsFort2Landing", error))
		return false;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: climbed to the sea fort landing and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(2, "seafortsFort1First", error);
}

bool BootstrapHost::verifyLightPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	if (!followHotspots({"right", "forward", "right", "forward"}, "wharfTunnFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(5, "forward"), "northHallFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(4, "forward"), "northHallFifth", error) ||
	    !followHotspots({"left", "forward", "forward", "right"}, "lightPuzz interact", error))
		return false;
	return rideLightTransport(frame, projector, error) &&
	       verifyPlanetSwitches(frame, projector, error) &&
	       verifySaveRoundtrip(3, "planetCentre", error);
}

bool BootstrapHost::rideLightTransport(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	debug(1, "Alida: reached the light puzzle controls");
	const struct {
		const char *control;
		const char *setting;
		const char *solution;
	} lights[] = {
		{"leftButton", "LiteL", "2"},
		{"middleButton", "LiteM", "9"},
		{"rightButton", "LiteR", "6"}
	};
	for (const auto &light : lights) {
		for (uint clicks = 0; _runtime.global(light.setting) != light.solution && clicks < 10; ++clicks) {
			if (!clickControl(light.control, "mouseDown", error))
				return false;
		}
		if (_runtime.global(light.setting) != light.solution) {
			error.message = Common::String::format("The light puzzle control %s did not reach its setting", light.control);
			return false;
		}
	}
	if (_runtime.global("lightPuzz") != "out" || _runtime.global("spun") != "20") {
		error.message = "The original light puzzle script did not accept the three lights";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved the original light puzzle and composed %u image or video layers", drawn);
	if (!followHotspots({"forward", "forward", "forward"}, "lightTRunnerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "planetTRunnerSeat") {
		error.message = "The light puzzle transport did not arrive at the Planet";
		return false;
	}
	if (!followHotspots({"forward"}, "planetTrunner", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: rode the T-Runner to the Planet and composed %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::verifyMoonPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "right", "forward"}, "wharfTunnFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(5, "forward"), "northHallFirst", error) ||
	    !followHotspots({"left", "forward", "forward", "right"}, "moontone", error))
		return false;

	struct Melody {
		Common::Array<Common::String> notes;
		const char *result;
	};
	const Melody melodies[] = {
		{{"c hi", "b", "g", "d", "e"}, "down"},
		{{"c lo", "a", "g", "c#", "c hi", "d#", "f", "g#", "f#", "e"}, "out"}
	};
	for (const Melody &melody : melodies) {
		for (const Common::String &note : melody.notes) {
			if (!clickControl(note, "mouseDown", error))
				return false;
			Common::String paused;
			for (uint tick = 0; tick < 180; ++tick) {
				if (!getProperty(0, "paused of player \"tempMovie\"", paused))
					break;
				if (paused == "true")
					break;
				if (!waitTicks(1)) {
					error = _eventError;
					return false;
				}
			}
			if (paused != "true") {
				error.message = Common::String::format("The Moon note %s did not finish", note.c_str());
				return false;
			}
		}

		if (_runtime.global("mTone") != melody.result) {
			error.message = Common::String::format("The Moon tone puzzle did not reach state %s", melody.result);
			return false;
		}
	}
	debug(1, "Alida: solved both original Moon tone melodies");

	if (!followHotspots({"forward", "forward", "forward"}, "moonTRunnerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "switchTRunnerSeat") {
		error.message = "The Moon T-Runner did not reach the Switch";
		return false;
	}
	uint drawn;
	if (!followHotspots({"forward"}, "BchamberSecond", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: rode the Moon T-Runner to the Switch and composed %u image or video layers", drawn);
	return verifySwitchFlyer(frame, projector, error);
}

bool BootstrapHost::verifySwitchFlyer(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"left", "forward", "forward"}, "CchamberEntry", error) ||
	    !followHotspots({"toTFlyer", "forward", "forward"}, "switchTFlyerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error) ||
	    !enterFlyerCode("TfSw", "4651", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "studyTFlyerSeat" || _runtime.global("TFlyerSwitch") != "1") {
		error.message = "The Switch T-Flyer did not arrive at the Study";
		return false;
	}
	uint drawn;
	if (!followHotspots({"forward", "forward"}, "studyTflyerAccess", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved the Switch T-Flyer puzzle and reached the Study passage with %u image or video layers", drawn);
	return verifySaveRoundtrip(6, "studyTflyer", error);
}

bool BootstrapHost::verifyConservatoryModel(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "forward", "forward"}, "studyTflyerTPikeLast", error) ||
	    !followHotspots(Common::Array<Common::String>(5, "forward"), "conservSouthWalk", error) ||
	    !followHotspots({"right", "forward", "left", "forward", "to model 1"}, "conservCentralPuzzle", error))
		return false;

	const Common::String solution = "70545";
	for (uint turn = 0; turn < solution.size() && _runtime.global("stone") != "1"; ++turn) {
		int slot;
		const Common::String state = _runtime.global("ptrollerPuzz");
		if (!parseCoordinate(_runtime.global("rotary"), slot) || slot < 1 ||
		    uint(slot) > solution.size() || state.size() != solution.size() ||
		    state[slot - 1] < '0' || state[slot - 1] > '7') {
			error.message = "The original Conservatory model has an invalid dial state";
			return false;
		}
		const uint presses = (solution[slot - 1] - state[slot - 1] + 8) % 8;
		for (uint press = 0; press < presses; ++press) {
			if (!clickControl("ptrollerButton", "mouseDown", error))
				return false;
		}
		if (_runtime.global("stone") != "1" && !clickControl("rotarySwitch", "mouseDown", error))
			return false;
	}
	if (_runtime.global("stone") != "1" || activeCard() != "conservCentre") {
		error.message = "The Conservatory model did not open the path into the Ballstone";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved the original Conservatory model and composed %u image or video layers", drawn);
	return verifySwitchSetting(frame, projector, error);
}

bool BootstrapHost::verifySwitchSetting(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"left", "forward", "left", "forward", "right", "forward"}, "TPikeFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(7, "forward"), "studyTflyer", error) ||
	    !followHotspots({"forward", "forward"}, "studyTFlyerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "switchTFlyerSeat") {
		error.message = "The Study T-Flyer did not return to the Switch";
		return false;
	}
	if (!followHotspots({"forward", "forward", "left", "forward", "forward", "forward"}, "AchamberExit", error) ||
	    !followHotspots({"left", "forward", "forward", "right"}, "p/troller interact", error))
		return false;

	for (uint press = 0; press < 14 && _runtime.global("drum") != "4"; ++press) {
		if (!clickControl("p/troller button", "mouseDown", error))
			return false;
	}
	if (_runtime.global("drum") != "4") {
		error.message = "The water tone machine did not reach the guitar's required setting";
		return false;
	}

	if (!followHotspots({"right", "forward", "forward", "right", "forward"}, "BchamberEntry", error) ||
	    !followHotspots({"left", "forward", "left", "up stairs", "left"}, "landing", error) ||
	    !clickControl("switchLever", "mouseDown", error))
		return false;
	if (_runtime.global("ball") != "v") {
		error.message = "The Switch did not reach the final guitar setting";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: set the original guitar Switch and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(7, "BchamberSecond", error);
}

bool BootstrapHost::verifyFretPuzzle(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward"}, "switchTRunnerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "moonTRunnerSeat") {
		error.message = "The Switch T-Runner did not return to the Moon";
		return false;
	}
	if (!followHotspots(Common::Array<Common::String>(5, "forward"), "northHallFirst", error) ||
	    !followHotspots({"left", "forward", "forward", "left", "forward", "forward", "right"}, "fretPuzz interact", error))
		return false;

	if (!setFretSelectors("22222222", error) || !verifyFretCodeClue(error) ||
	    !setFretSelectors("12131214", error))
		return false;
	if (_runtime.global("fretPuzz") != "out") {
		error.message = "The original fret puzzle did not reveal its T-Runner";
		return false;
	}
	debug(1, "Alida: solved the original eight-selector fret puzzle");
	if (!followHotspots({"forward", "forward", "forward"}, "fretTRunnerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "gibsMillTRunnerSeat") {
		error.message = "The fret T-Runner did not arrive at the Peghead";
		return false;
	}
	uint drawn;
	if (!followHotspots({"forward"}, "GibsMill-trunner", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: rode the original fret T-Runner to the Peghead and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(8, "GibsMill-trunner", error);
}

bool BootstrapHost::setFretSelectors(const Common::String &solution, ScriptError &error) {
	const Common::String initial = _runtime.global("fretNumbers");
	if (initial.size() != solution.size()) {
		error.message = "The fret cabinet has an invalid number of selectors";
		return false;
	}
	for (uint i = 0; i < solution.size(); ++i) {
		if (initial[i] < '1' || initial[i] > '4') {
			error.message = "A fret selector is out of range";
			return false;
		}
		const uint presses = (solution[i] - initial[i] + 4) % 4;
		for (uint press = 0; press < presses; ++press) {
			if (!clickControl(Common::String::format("fret %u rct", i + 1), "mouseDown", error))
				return false;
		}
	}
	return true;
}

bool BootstrapHost::verifyFretCodeClue(ScriptError &error) {
	int target;
	Common::Point point;
	if (!findHotspot("fretPuzzButton", target, point, error))
		return false;
	Selector image;
	image.kind = "image";
	image.key = "rct";
	const int background = findControl(*_currentStack, _currentCard, -1, image);
	if (background < 0) {
		error.message = "The original fret cabinet has no background image";
		return false;
	}

	class FretRelease : public Common::EventSource {
	public:
		FretRelease(OSystem &system, const ControlRecord &background, const Common::Point &point)
			: _system(system), _background(background), _point(point), _deadline(system.getMillis() + 12000) {}
		bool pollEvent(Common::Event &event) override {
			if (released)
				return false;
			revealed = _background.mediaPath.hasSuffixIgnoreCase("/fretPuzzleVaultDoorsCode.jpg");
			if (!revealed && int32(_system.getMillis() - _deadline) < 0)
				return false;
			event.type = Common::EVENT_LBUTTONUP;
			event.mouse = _point;
			released = true;
			return true;
		}
		bool allowMapping() const override { return false; }
		bool released = false;
		bool revealed = false;
	private:
		OSystem &_system;
		const ControlRecord &_background;
		Common::Point _point;
		uint32 _deadline;
	} release(_system, _currentStack->controls[background], point);

	Common::EventManager *events = _system.getEventManager();
	Common::Event event;
	event.type = Common::EVENT_LBUTTONDOWN;
	event.mouse = point;
	events->pushEvent(event);
	pumpWaitEvents();
	Common::EventDispatcher *dispatcher = events->getEventDispatcher();
	dispatcher->registerSource(&release, false);
	const bool pressed = pointerMessage(target, "mouseDown", error);
	dispatcher->unregisterSource(&release);
	if (!release.released) {
		event.type = Common::EVENT_LBUTTONUP;
		events->pushEvent(event);
		pumpWaitEvents();
	}
	_queuedInput.clear();
	if (!pressed)
		return false;
	if (!release.revealed) {
		error.message = "Holding the original fret button did not reveal the vault code";
		return false;
	}
	debug(1, "Alida: holding the original fret button revealed the vault code at all twos");
	return true;
}

bool BootstrapHost::verifyArinVault(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (activeCard() == "wharfSouth" && !followHotspots({"right", "forward"}, "wharfCentre", error))
		return false;
	if (_runtime.global("spun") == "4" && !clickControl("right", "mouseUp", error))
		return false;
	if (!followHotspots({"forward", "forward", "forward", "forward", "right", "forward", "forward", "forward", "left"},
	                   "conalTunnFifth", error) ||
	    !followHotspots(Common::Array<Common::String>(8, "forward"), "conalSuppExit", error) ||
	    !followHotspots({"left", "down"}, "conalSuppExit down", error) ||
	    !clickControl("uv lite button", "mouseDown", error) ||
	    !followHotspots({"up", "left", "forward", "down", "conalPuzzle"}, "conalSuppPuzzle interact", error))
		return false;

	const struct {
		const char *control;
		const char *state;
		Common::Point advance;
	} thumbs[] = {{"thumbL", "conalPuzzL", {0, -16}}, {"thumbM", "conalPuzzM", {-16, 0}}, {"thumbR", "conalPuzzR", {0, 16}}};
	for (const auto &thumb : thumbs) {
		int position;
		if (!parseCoordinate(_runtime.global(thumb.state), position) || position < 1 || position > 6) {
			error.message = "A Conal thumb control has an invalid position";
			return false;
		}
		const int direction = position <= 4 ? -1 : 1;
		const Common::Point delta(thumb.advance.x * direction, thumb.advance.y * direction);
		const int presses = position <= 4 ? position - 1 : 7 - position;
		for (int press = 0; press < presses; ++press) {
			if (!dragControl(thumb.control, delta, error))
				return false;
		}
		if (_runtime.global(thumb.state) != "1") {
			error.message = "An original Conal thumb did not reach its solution";
			return false;
		}
	}
	if (_runtime.global("conal") != "ld") {
		error.message = "The original Conal controls did not lower the ladder";
		return false;
	}
	debug(1, "Alida: solved the original Conal thumb controls using the original mouse drags");
	if (!followHotspots({"up", "forward", "left", "forward"}, "conalLadderFirst", error) ||
	    !followHotspots({"up", "up", "up", "forward", "forward", "up", "up", "right", "forward", "forward", "right", "door"},
	                    "conalPrisVdoorInteract", error))
		return false;
	if (!armVault("conalPrisStatus", error))
		return false;
	if (_runtime.global("vaultStatus") != "0") {
		error.message = "The original Arin vault did not accept the code with the central vault locked";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: armed Arin's original vault independently of the central vault and composed %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::enterPegheadController(const char *destination, ScriptError &error) {
	return followHotspots({"forward 10", "forward", "forward", "forward", "forward"}, destination, error);
}

bool BootstrapHost::leavePegheadController(const char *destination, ScriptError &error) {
	return followHotspots({"up", "right", "right", "forward", "forward", "forward", "forward", "forward", "forward 11"},
	                      destination, error);
}

bool BootstrapHost::verifyMenus(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	initDisplay(frame.w, frame.h, frame.format);

	class ChooserCancel : public Common::EventSource {
	public:
		explicit ChooserCancel(OSystem &system) : _system(system) {}
		bool pollEvent(Common::Event &event) override {
			if (!_armed)
				return false;
			const uint32 now = _system.getMillis();
			if (!_deadline)
				_deadline = now + 500;
			if (int32(now - _deadline) < 0)
				return false;
			event.type = Common::EVENT_KEYDOWN;
			event.kbd.keycode = Common::KEYCODE_ESCAPE;
			_armed = false;
			return true;
		}
		void arm() { _armed = true; _deadline = 0; }
		bool allowMapping() const override { return false; }
	private:
		OSystem &_system;
		uint32 _deadline = 0;
		bool _armed = false;
	} cancel(_system);

	const auto useMenu = [&](uint32 id, const Common::Array<Common::KeyCode> &keys) {
		// Let the original idle handler open its menu bar at the top of the card.
		if (_runtime.global("mD") != "0") {
			_pointerPosition = Common::Point(1, frame.h - 1);
			if (!waitTicks(30) || !deliverPending())
				return false;
		}
		_pointerPosition = Common::Point(1, 1);
		if (!waitTicks(30) || !deliverPending())
			return false;
		Common::Array<uint> order;
		visibleControls(order, -1);
		for (uint index : order) {
			const ControlRecord &control = _currentStack->controls[index];
			if (control.object.id != id || !isMenuButton(control))
				continue;
			const Common::Rect &rect = control.object.bounds;
			_pointerPosition = Common::Point(rect.left + rect.width() / 2, rect.top + 1);
			if (hitControl(_pointerPosition) != (int)index)
				break;
			for (Common::KeyCode key : keys) {
				Common::Event event;
				event.type = Common::EVENT_KEYDOWN;
				event.kbd.keycode = key;
				_system.getEventManager()->pushEvent(event);
			}
			if (id == 1037)
				cancel.arm();
			return openMenu(index, error);
		}
		error.message = Common::String::format("The original menu control %u did not appear (mD=%s noMenus=%s pending=%u visible=%u target=%d)",
		                                      id, _runtime.global("mD").c_str(), _runtime.global("noMenus").c_str(),
		                                      _pending.size(), order.size(), hitControl(_pointerPosition));
		return false;
	};

	using namespace Common;
	if (!useMenu(1038, {KEYCODE_HOME, KEYCODE_RETURN}))
		return false;
	if (_runtime.global("snd") != "0") {
		error.message = "The original Sound menu did not turn the volume off";
		return false;
	}
	debug(1, "Alida: original Sound menu updated the DVD volume through menuPick");
	const Common::String scene = activeCard();
	EventDispatcher *dispatcher = _system.getEventManager()->getEventDispatcher();
	dispatcher->registerSource(&cancel, false);
	const bool loaded = useMenu(1037, {KEYCODE_HOME, KEYCODE_DOWN, KEYCODE_RETURN});
	const bool saved = loaded && useMenu(1037, {KEYCODE_HOME, KEYCODE_DOWN, KEYCODE_DOWN, KEYCODE_RETURN});
	dispatcher->unregisterSource(&cancel);
	if (!loaded || !saved)
		return false;
	if (activeCard() != scene) {
		error.message = "Cancelling a native File menu dialog changed the current card";
		return false;
	}
	debug(1, "Alida: both native File dialogs closed and kept the original scene");
	return true;
}

bool BootstrapHost::verifyBud(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "left", "forward", "forward", "forward"}, "GibsMill-eastAisleBack", error) ||
	    !followHotspots({"left", "forward to Philip", "forward", "right", "to stairwell"}, "philipStairwellFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(4, "forward"), "underWalkContrllr", error) ||
	    !followHotspots({"right", "forward to contrllr"}, "underWalkContrllr interact", error) ||
	    !clickControl("main button", "mouseUp", error))
		return false;
	if (activeCard() != "underWalkContrllr interact" || _runtime.global("budUp") == "B") {
		error.message = "The original Bud mechanism accepted its initial settings";
		return false;
	}
	for (uint index = 1; index <= 8; ++index) {
		const Common::String setting = Common::String::format("rotoct%u", index);
		if (_runtime.global(setting) == "1" &&
		    !clickControl(Common::String::format("rotoct %u button", index), "mouseUp", error))
			return false;
		if (_runtime.global(setting) != "2") {
			error.message = Common::String::format("The original Bud control %u did not reach its solution", index);
			return false;
		}
	}
	if (!clickControl("main button", "mouseUp", error) || _runtime.global("budUp") != "B" ||
	    activeCard() != "underWalkContrllr") {
		if (error.message.empty())
			error.message = "The original Bud mechanism did not rise";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: raised the original Bud mechanism and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(13, "underWalkContrllr", error, false);
}

bool BootstrapHost::verifyBudShaft(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"left", "forward", "forward", "forward", "right", "forward"}, "underWalkBud interact", error) ||
	    !clickControl("open bud hatchL", "mouseUp", error))
		return false;
	if (_runtime.global("budHatch") != "1") {
		error.message = "The original Bud lift hatch did not open";
		return false;
	}
	if (!followHotspots({"open bud hatchL"}, "underWalkBud inside", error) ||
	    !clickControl("bud button", "mouseDown", error) ||
	    !followHotspots(Common::Array<Common::String>(4, "forward"), "budSubAreaFirst", error) ||
	    !followHotspots({"right", "forward", "forward", "forward", "forward", "forward", "down", "toSpherin"},
	                    "budSubAreaSpherinInteract", error) || !clickControl("handle", "mouseDown", error))
		return false;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: rode the original Bud lift and played its Spherin with %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::verifyPeghead(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"left", "forward", "right", "forward", "forward", "left", "forward"}, "GibsMill-westAisleMiddlePin", error) ||
	    !enterPegheadController("cogsPinContrllr WM interact", error) ||
	    !clickControl("contrllr button", "mouseDown", error))
		return false;
	if (_runtime.global("WPos") != "2") {
		error.message = "The original west Peghead controller did not engage";
		return false;
	}
	if (!leavePegheadController("GibsMill-westAisleMiddle", error) ||
	    !followHotspots({"right", "forward", "left", "forward", "left"}, "GibsMill-contrllr", error) ||
	    !clickControl("controller", "mouseDown", error) ||
	    !clickControl("contrllr button", "mouseUp", error))
		return false;
	if (_runtime.global("gibsMillContr") != "2") {
		error.message = "The Peghead controller did not power the eastern aisle";
		return false;
	}

	if (!followHotspots({"step back L", "right", "forward", "forward"}, "GibsMill-eastAisleCentrePin", error) ||
	    !enterPegheadController("cogsPinContrllr EC interact", error) ||
	    !clickControl("contrllr button", "mouseDown", error) ||
	    !leavePegheadController("GibsMill-eastAisleCentre", error) ||
	    !followHotspots({"right", "forward", "right", "forward"}, "GibsMill-eastAisleMiddlePin", error) ||
	    !enterPegheadController("rotaPinContrllr EM interact", error))
		return false;
	for (uint press = 0; press < 14 && _runtime.global("rota") != "sw"; ++press) {
		if (!clickControl("contrllr button", "mouseDown", error))
			return false;
	}

	if (!leavePegheadController("GibsMill-eastAisleMiddle", error) ||
	    !followHotspots({"right", "forward", "right", "forward to Philip"}, "GibsMill-eastAisleBackPin", error) ||
	    !enterPegheadController("cogsPinContrllr EB interact", error) ||
	    !clickControl("contrllr button", "mouseDown", error))
		return false;
	if (_runtime.global("NPos") != "2" || _runtime.global("NWPos") != "1" ||
	    _runtime.global("WPos") != "2" || _runtime.global("SWPos") != "1" ||
	    _runtime.global("SPos") != "2" || _runtime.global("rota") != "sw") {
		error.message = "The Peghead controllers did not reach the original guitar settings";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: set the original Peghead controllers and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(9, "GibsMill-trunner", error);
}

bool BootstrapHost::verifyAlphabeter(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	// Enter the rune panel from the same orientation as the Water House approach.
	_runtime.setGlobal("spun", "2");
	if (!go("card \"alphabeter\"") || !followHotspots({"right"}, "alphabeter", error) ||
	    !clickControl("railButton", "mouseDown", error))
		return false;
	if (activeCard() != "alphabeter interact" || _runtime.global("alphaComb") != "000000" ||
	    !clickControl("mainButt", "mouseUp", error)) {
		if (error.message.empty())
			error.message = "The original Alphabeter did not open with a cleared panel";
		return false;
	}
	if (_runtime.global("timerOn") != "0") {
		error.message = "The original Alphabeter accepted the empty panel";
		return false;
	}
	const auto checkTimer = [&](const char *name) {
		const Common::String handle = _runtime.global("pendMssg");
		uint matching = 0;
		bool ownsTimer = false;
		for (const PendingMessage &pending : _pending) {
			if (pending.message.equalsIgnoreCase("driveTimer1") ||
			    pending.message.equalsIgnoreCase("driveTimer2")) {
				++matching;
				ownsTimer = pending.message.equalsIgnoreCase(name) &&
				            handle == Common::String::format("%u", pending.id);
			}
		}
		if (matching == 1 && ownsTimer)
			return true;
		error.message = "Alphabeter did not replace its previous timer";
		return false;
	};
	if (!followHotspots({"butt1", "lit3", "mainButt"}, "alphabeter interact", error) || !checkTimer("driveTimer1") ||
	    !followHotspots({"up"}, "alphabeter up", error) || !checkTimer("driveTimer2") ||
	    !followHotspots({"down"}, "alphabeter interact", error) || !checkTimer("driveTimer1") ||
	    !followHotspots({"up"}, "alphabeter up", error) || !checkTimer("driveTimer2") ||
	    !verifySaveRoundtrip(14, "alphabeter up", error, false) || !checkTimer("driveTimer2"))
		return false;
	uint script;
	Common::String screen;
	uint drawn;
	if (_runtime.global("alphaComb") != "101000" || _runtime.global("timerOn") != "1" ||
	    !scriptId(_currentStack->cards[_currentCard].object, script) ||
	    !getProperty(script, "filename of image \"screen\"", screen) || !screen.hasSuffixIgnoreCase("/a101000.jpg") ||
	    !compose(frame, projector, drawn, error)) {
		if (error.message.empty())
			error.message = "The original Alphabeter did not show the chosen symbol";
		return false;
	}
	for (uint tick = 0; tick < 720 && _runtime.global("timerOn") == "1"; tick += 10) {
		if (!waitTicks(10) || !deliverPending()) {
			error = _eventError;
			return false;
		}
	}
	if (_runtime.global("timerOn") != "0" || _runtime.global("alphaComb") != "000000" ||
	    !getProperty(script, "filename of image \"screen\"", screen) || !screen.empty()) {
		error.message = "The original Alphabeter timer did not clear the symbol and panel";
		return false;
	}
	debug(1, "Alida: original Alphabeter rejected an empty panel, decoded a symbol and reset by timer");
	debug(1, "Alida: switching views cancelled and replaced the original Alphabeter timer");
	return followHotspots({"down"}, "alphabeter interact", error);
}

bool BootstrapHost::verifyTurretMarbles(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "right", "forward"}, "wharfTunnFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(7, "forward"), "northHallThird", error) ||
	    !followHotspots({"right", "forward", "left", "forward", "left"}, "footbrSwitch interact", error))
		return false;
	if (_runtime.global("footbrDoor") == "1" && !clickControl("switchPatch", "mouseDown", error))
		return false;
	if (!followHotspots({"MVault access", "forward", "forward", "forward"}, "footbrTurnkeyCentre", error) ||
	    !followHotspots({"left", "forward", "right"}, "footbrTurnkeyWestFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(8, "forward"), "turretInteract", error))
		return false;

	const struct {
		const char *control;
		const char *state;
		const char *moves;
	} marbles[] = {
		{"top", "marbleOrderTop", "RRRUUU"},
		{"mid", "marbleOrderMid", "ULLLU"},
		{"bot", "marbleOrderBot", "RUURU"}
	};
	for (const auto &marble : marbles) {
		for (char move : Common::String(marble.moves)) {
			const Common::Point delta(move == 'L' ? -16 : move == 'R' ? 16 : 0, move == 'U' ? -16 : 0);
			if (!dragControl(marble.control, delta, error))
				return false;
		}
		if (_runtime.global(marble.state) != "10") {
			error.message = Common::String::format("The original turret %s marble did not finish its sequence", marble.control);
			return false;
		}
	}
	if (_runtime.global("sphereGate") != "1" || _runtime.global("turretPuzz") != "000") {
		error.message = "The original turret marbles did not unlock the sphere gate";
		return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved all three original turret marbles and composed the unlocked sphere gate with %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::armVault(const char *state, ScriptError &error) {
	for (char bit : Common::String("01101011")) {
		if (!clickControl(bit == '0' ? "top button" : "bottom button", "mouseDown", error))
			return false;
	}
	if (_runtime.global(state) == "1")
		return true;
	error.message = Common::String::format("The original vault code was rejected on card %s", activeCard().c_str());
	return false;
}

bool BootstrapHost::approachStrummer(ScriptError &error, bool armMainVault) {
	if (!followHotspots({"step back left", "right", "forward", "forward", "right", "down", "down", "right"}, "conalAccessTunnThird", error) ||
	    !followHotspots({"forward", "forward", "right", "down", "downLadder", "down", "down", "step back left", "right"},
	                    "conalSuppRingFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(6, "forward"), "conalTunnFifth", error) ||
	    !followHotspots({"right", "forward", "forward", "forward", "left", "forward", "forward", "forward"},
	                    "wharfCentre", error) ||
	    !followHotspots({"left", "forward"}, "wharfTunnFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(5, "forward"), "northHallFirst", error) ||
	    !followHotspots({"forward", "forward", "right", "forward", "right", "forward", "right"},
	                    "mVaultSwitch interact", error))
		return false;
	if (_runtime.global("MVaultDoor") == "0" && !clickControl("switchPatch", "mouseDown", error))
		return false;
	if (!followHotspots({"MVault access"}, "northHallSecond", error) ||
	    !followHotspots(Common::Array<Common::String>(4, "forward"), "mainVaultFirst", error) ||
	    !followHotspots({"right", "forward"}, "mainVaultSecond", error))
		return false;
	if (armMainVault) {
		if (!followHotspots({"left", "vault door"}, "mainVaultDoor interact", error) ||
		    !armVault("vaultStatus", error) ||
		    !followHotspots({"step back right", "right"}, "mainVaultSecond", error))
			return false;
		debug(1, "Alida: armed the original central vault with its two-button code");
	}
	if (!followHotspots({"forward", "forward"}, "mainVaultFourth", error) ||
	    !followHotspots({"right", "MVLiftForward"}, "MVJacklift internal", error) ||
	    !clickControl("MVJackliftButton", "mouseDown", error) ||
	    !followHotspots({"forward"}, "strummerInteract", error))
		return false;
	if (_runtime.global("conalPrisStatus") == "1")
		debug(1, "Alida: reached the original strummer with Arin's vault ready");
	else
		debug(1, "Alida: reached the original strummer with Arin's vault locked");
	return true;
}

bool BootstrapHost::approachFinalVaults(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector,
                                        ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	return followHotspots({"right", "right", "right", "right"}, "planetCentre", error) &&
	       followHotspots(Common::Array<Common::String>(4, "forward"), "planetTRunnerSeat", error) &&
	       clickControl("TRunnerActivator", "mouseDown", error) &&
	       followHotspots({"forward", "forward", "forward", "forward", "forward"}, "northHallFifth", error) &&
	       followHotspots({"right", "forward", "forward", "forward", "forward"}, "northHallFirst", error) &&
	       followHotspots(Common::Array<Common::String>(6, "forward"), "wharfCentre", error) &&
	       verifyArinVault(frame, projector, error);
}

bool BootstrapHost::verifyGoodEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!approachFinalVaults(frame, projector, error) || !approachStrummer(error) ||
	    !clickControl("strummerSwitch", "mouseDown", error))
		return false;
	if (_runtime.global("Luke") != "7" || _runtime.global("vaultStatus") != "1") {
		error.message = "The first original strum did not release Arin and enable the central vault";
		return false;
	}
	debug(1, "Alida: the first original strum released Arin");
	if (!clickControl("strummerSwitch", "mouseDown", error))
		return false;
	if (_runtime.global("Luke") != "13" || _runtime.global("vaultStatus") != "0") {
		error.message = "The second original strum did not trap Kivas and restore the lift";
		return false;
	}
	debug(1, "Alida: the second original strum trapped Kivas and restored the lift");
	return verifyBalconyEnding(frame, projector, error);
}

bool BootstrapHost::verifyVaultFinales(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!approachFinalVaults(frame, projector, error))
		return false;
	Common::MemoryWriteStreamDynamic snapshot(DisposeAfterUse::YES);
	if (!saveExactGame(snapshot, error) || !approachStrummer(error, true) ||
	    !clickControl("strummerSwitch", "mouseDown", error))
		return false;
	if (_runtime.global("Luke") != "13" || _runtime.global("vaultStatus") != "0") {
		error.message = "Opening both original vaults did not trap Kivas on the first strum";
		return false;
	}
	debug(1, "Alida: both original vaults opened and Arin trapped Kivas on the first strum");
	if (!verifyBalconyEnding(frame, projector, error))
		return false;

	Common::MemoryReadStream data(snapshot.getData(), snapshot.size());
	if (!loadGame(data, error) || !clickControl("top button", "mouseDown", error))
		return false;
	if (_runtime.global("conalPrisStatus") != "0") {
		error.message = "The original Arin vault did not relock";
		return false;
	}
	if (!approachStrummer(error, true) || !clickControl("strummerSwitch", "mouseDown", error))
		return false;
	if (_runtime.global("Luke") != "11") {
		error.message = "Opening only the central vault did not let Kivas win";
		return false;
	}
	for (uint tick = 0; tick < 4500 && activeCard() != "CreditsCard"; tick += 15) {
		if (!waitTicks(15) || !deliverPending()) {
			error = _eventError;
			return false;
		}
	}
	if (activeCard() != "CreditsCard") {
		error.message = "The original Kivas ending did not reach the credits";
		return false;
	}
	debug(1, "Alida: opening only the original central vault let Kivas win and reached the credits");
	return clickControl("ok", "mouseDown", error) && activeCard() == "StartCard";
}

bool BootstrapHost::verifyBalconyEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"left", "strumLiftForward"}, "strumJacklift internal", error) ||
	    !clickControl("MVJackliftButton", "mouseDown", error) ||
	    !followHotspots({"forward", "left"}, "mainVaultFourth", error) ||
	    !followHotspots(Common::Array<Common::String>(3, "forward"), "mainVaultFirst", error) ||
	    !followHotspots({"left", "forward", "forward", "forward", "forward"}, "northHallSecond", error) ||
	    !clickControl("right", "mouseUp", error) ||
	    !followHotspots(Common::Array<Common::String>(7, "forward"), "CreditsCard", error))
		return false;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the original positive ending and composed the credits with %u image or video layers", drawn);

	uint pages = 0;
	for (uint tick = 0; tick < 2700 && pages != 255; tick += 5) {
		int page;
		if (!parseCoordinate(_runtime.global("credits"), page) || page < 1 || page > 8) {
			error.message = "The original credits have an invalid page";
			return false;
		}
		pages |= 1U << (page - 1);
		if (pages != 255 && (!waitTicks(5) || !deliverPending())) {
			error = _eventError;
			return false;
		}
	}
	if (pages != 255) {
		error.message = "The original positive ending did not display all eight credits pages";
		return false;
	}
	debug(1, "Alida: displayed all eight original ending credits pages");
	if (!clickControl("ok", "mouseDown", error) || activeCard() != "StartCard")
		return false;
	debug(1, "Alida: returned to the original start menu after the positive ending");
	return true;
}

bool BootstrapHost::verifyStudyPrison(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "forward", "forward"}, "studyTflyerTPikeLast", error) ||
	    !followHotspots(Common::Array<Common::String>(5, "forward"), "conservSouthWalk", error) ||
	    !followHotspots({"right", "forward", "forward", "forward", "forward"}, "conservNorthWalk", error) ||
	    !followHotspots({"right", "forward"}, "TPikeFirst", error) ||
	    !followHotspots(Common::Array<Common::String>(6, "forward"), "studyPrisAccess", error) ||
	    !followHotspots({"left", "right"}, "studyPrisAccess", error))
		return false;
	if (_runtime.global("Leval") != "1") {
		error.message = "The original Study prison conversation did not finish";
		return false;
	}
	if (!followHotspots({"right"}, "studyPrisAccess", error))
		return false;

	struct Dial {
		const char *button;
		const char *state;
		uint target;
	};
	const Dial dials[] = {{"ADialButt", "Apos", 21}, {"BDialButt", "Bpos", 22}};
	for (const Dial &dial : dials) {
		int position;
		if (!parseCoordinate(_runtime.global(dial.state), position) || position < 1 || position > 24) {
			error.message = Common::String::format("The prison dial %s has an invalid position", dial.button);
			return false;
		}
		uint presses = (dial.target + 24 - position) % 24;
		while (presses--) {
			if (!clickControl(dial.button, "mouseDown", error))
				return false;
		}
		if (_runtime.global(dial.state) != Common::String::format("%u", dial.target)) {
			error.message = Common::String::format("The prison dial %s did not reach %u", dial.button, dial.target);
			return false;
		}
	}
	if (!clickControl("jailDeviceButt", "mouseDown", error))
		return false;
	if (_runtime.global("Leval") != "10") {
		error.message = "The Study prison device did not open the door";
		return false;
	}
	debug(1, "Alida: solved the original Study prison dials");

	if (!followHotspots({"forward"}, "playPrisSeat", error))
		return false;
	return verifyPrisonEnding(frame, projector, error);
}

bool BootstrapHost::verifyPrisonEnding(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"rct", "right", "right", "forward", "forward", "door"}, "playPrisDoor", error) ||
	    !clickControl("doorKnob", "mouseDown", error))
		return false;
	if (_runtime.global("beenToDoor") != "1") {
		error.message = "The original prison door visit did not enable the ending";
		return false;
	}
	if (!followHotspots({"left", "right", "right", "forward", "forward", "down", "seat", "rct"},
	                    "CreditsCard", error))
		return false;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the original prison ending and composed the credits with %u image or video layers", drawn);

	return clickControl("ok", "mouseDown", error) && activeCard() == "StartCard";
}

bool BootstrapHost::verifyPlanetSwitches(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (!followHotspots({"forward", "forward", "forward"}, "planetCentre", error) ||
	    !followHotspots({"left", "left", "forward", "forward", "toLiteSwitch"}, "planetSwitch interactE", error))
		return false;

	const char *switches[] = {"liteSwitchEast", "liteSwitchWest"};
	for (const char *state : switches) {
		if (!clickControl("open switch door", "mouseDown", error) ||
		    !clickControl("switch button", "mouseUp", error))
			return false;
		if (_runtime.global(state) != "1") {
			error.message = Common::String::format("The Planet switch %s did not turn on", state);
			return false;
		}
		debug(1, "Alida: turned on the original Planet switch %s", state);

		if (activeCard() == "planetSwitch interactE" &&
		    (!followHotspots({"step back left", "right", "forward", "forward"}, "planetCentre", error) ||
		     !followHotspots({"forward", "forward", "toLiteSwitch"}, "planetSwitch interactW", error)))
			return false;
	}

	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: activated both Planet switches and composed %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::enterPlanetPot(const Common::String &region, ScriptError &error) {
	return followHotspots(Common::Array<Common::String>(5, "forward"), ("planetPotLift interact" + region).c_str(), error) &&
	       followHotspots({"potLift forward", "potLift forward"}, ("planetPotLift internal" + region).c_str(), error) &&
	       followHotspots({"potLiftDoor", "up button"}, "potLiftInternalFloor", error);
}

bool BootstrapHost::activatePlanetPot(ScriptError &error) {
	if (!clickControl("up button", "mouseDown", error) ||
	    !followHotspots({"forward & door", "forward & door"}, "potGlobeSwitch interact", error) ||
	    !clickControl("open switch door", "mouseDown", error) ||
	    !clickControl("switch button", "mouseUp", error))
		return false;
	if (_runtime.global("potSystem") != "W") {
		error.message = "The original upper light did not power the Planet potentiometer";
		return false;
	}
	return followHotspots({"right", "right", "forward", "potLiftDoor"}, "potLiftInternalGlobe", error) &&
	       clickControl("down button", "mouseDown", error) &&
	       followHotspots({"forward & door", "forward & door"}, "potSunTableW", error) &&
	       clickControl("sunTableFrontButton", "mouseUp", error);
}

bool BootstrapHost::exitPlanetPot(const Common::String &region, ScriptError &error) {
	return followHotspots({"left", "left", "forward", "potLiftDoor"}, "potLiftInternalFloor", error) &&
	       clickControl("down button", "mouseDown", error) &&
	       followHotspots({"forward & door", "forward & door"}, ("planetPotLift interact" + region).c_str(), error) &&
	       followHotspots(Common::Array<Common::String>(5, "forward"), "planetCentre", error);
}

bool BootstrapHost::verifyPotAccess(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "right", "forward"}, "gibsMillTRunnerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "fretTRunnerSeat") {
		error.message = "The Peghead T-Runner did not return to the Fret cabinet";
		return false;
	}
	if (!followHotspots(Common::Array<Common::String>(5, "forward"), "northHallThird", error) ||
	    !followHotspots({"left", "forward", "forward", "left", "forward", "forward", "right"}, "lightPuzz interact", error) ||
	    !rideLightTransport(frame, projector, error) || !verifyPlanetSwitches(frame, projector, error) ||
	    !followHotspots({"step back right", "left", "forward", "forward"}, "planetCentre", error))
		return false;
	return verifySaveRoundtrip(10, "planetCentre", error);
}

bool BootstrapHost::verifyPlanetPots(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	const struct {
		const char *region;
		int facing;
		const char *control;
		const char *alternate;
		const char *state;
		const char *setting;
	} pots[] = {
		{"NE", 21, "planet 1", "planet 18", "potSys1P", "01"},
		{"NW", 27, "planet 16", "planet 14", "potSys2P", "16"},
		{"SW", 25, "planet 17", "planet 10", "potSys3P", "17"},
		{"SE", 23, "planet 7", "planet 6", "potSys4P", "07"}
	};
	for (const auto &pot : pots) {
		int facing;
		if (!parseCoordinate(_runtime.global("spun"), facing) || facing < 20 || facing > 27) {
			error.message = "The Planet center has an invalid viewing angle";
			return false;
		}
		const int turns = (pot.facing - facing + 8) % 8;
		for (int turn = 0; turn < turns; ++turn) {
			if (!clickControl("right", "mouseUp", error))
				return false;
		}
		if (!enterPlanetPot(pot.region, error) || !activatePlanetPot(error))
			return false;
		// The second table starts with the winning planet selected but stationary.
		if (_runtime.global(pot.state) == pot.setting &&
		    !clickControl(pot.alternate, "mouseUp", error))
			return false;
		if (!clickControl(pot.control, "mouseUp", error))
			return false;
		if (_runtime.global(pot.state) != pot.setting || _runtime.global("potSystem") != "P") {
			error.message = Common::String::format("The original %s potentiometer did not take planet %s", pot.region, pot.setting);
			return false;
		}
		debug(1, "Alida: set the original %s Planet potentiometer to %s", pot.region, pot.setting);
		if (!exitPlanetPot(pot.region, error))
			return false;
	}
	uint drawn;
	if (_runtime.global("potCommenced") != "1111") {
		error.message = "The four original Planet potentiometers are not all active";
		return false;
	}
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: set all four original Planet potentiometers and composed %u image or video layers", drawn);
	return verifySaveRoundtrip(11, "planetCentre", error);
}

bool BootstrapHost::enterFlyerCode(const char *state, const char *solution, ScriptError &error) {
	const char *const buttons[] = {"A", "B", "C", "D"};
	const Common::String code = _runtime.global(state);
	if (code.size() != ARRAYSIZE(buttons)) {
		error.message = "The T-Flyer code does not have four symbols";
		return false;
	}
	for (uint i = 0; i < ARRAYSIZE(buttons); ++i) {
		if (code[i] < '1' || code[i] > '6') {
			error.message = "The T-Flyer has an invalid symbol";
			return false;
		}
		const uint presses = (solution[i] - code[i] + 6) % 6;
		for (uint press = 0; press < presses; ++press) {
			if (!clickControl(buttons[i], "mouseDown", error))
				return false;
		}
	}
	if (_runtime.global(state) == solution)
		return true;
	error.message = "The T-Flyer buttons did not produce the requested code";
	return false;
}

bool BootstrapHost::verifyPlanetFlyer(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (_runtime.global("liteSwitchEast") != "1" || _runtime.global("liteSwitchWest") != "1") {
		error.message = "The Planet save did not retain both activated switches";
		return false;
	}
	if (!followHotspots(Common::Array<Common::String>(5, "forward"), "TFlyerSeatPL->JA", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;

	// An incorrect code must leave the seat and the console available.
	if (!clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "TFlyerSeatPL->JA" || _runtime.global("TFlyerPLswitch") != "0") {
		error.message = "The Planet T-Flyer accepted its initial code";
		return false;
	}
	debug(1, "Alida: the Planet T-Flyer refused the initial code");

	if (!enterFlyerCode("TfPl", "2222", error) || !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "TFlyerSeatJA->PL" || _runtime.global("TFlyerPLswitch") != "1") {
		error.message = "The Planet T-Flyer did not arrive at Jack";
		return false;
	}
	uint drawn;
	if (!followHotspots({"forward"}, "jackWalkFirst", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: solved the Planet T-Flyer puzzle and arrived at Jack with %u image or video layers", drawn);
	return verifySaveRoundtrip(4, "jackWalkFirst", error);
}

bool BootstrapHost::verifyJackAndLift(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "left", "forward", "window", "down"}, "jackNEwindow dn", error))
		return false;

	uint id = 0;
	for (const PendingMessage &event : _pending) {
		if (event.message.equalsIgnoreCase("flashNE") && event.position.stack == _currentStack &&
		    event.position.card == _currentCard) {
			id = event.id;
			break;
		}
	}
	if (!id) {
		error.message = "Jack's northeast window did not schedule its original lamp message";
		return false;
	}
	if (!waitTicks(61) || !deliverPending()) {
		error = _eventError;
		return false;
	}
	for (const PendingMessage &event : _pending) {
		if (event.id == id) {
			error.message = "Jack's northeast window lamp message was not delivered";
			return false;
		}
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: Jack's northeast window received its original named card message and composed %u image or video layers", drawn);

	if (!followHotspots({"step back left", "right", "right", "forward"}, "jackWalkSecond", error) ||
	    !followHotspots({"right", "forward", "forward", "right", "forward"}, "jackNW", error) ||
	    !followHotspots({"right", "forward", "forward", "right", "jackLiftForward"}, "jacklift internalTop", error) ||
	    !clickControl("MVJackliftButton", "mouseUp", error) ||
	    !followHotspots({"forward"}, "mangrovesJackDoorSecond", error) ||
	    !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: rode Jack's original lift to the Mangroves and composed %u image or video layers", drawn);

	if (!followHotspots({"forward"}, "mangrovesJackDoorFirst", error) ||
	    !clickControl("handle", "mouseUp", error) ||
	    !followHotspots({"forward", "forward"}, "mangrovesWalkFirst", error))
		return false;
	uint32 previousBirdTimer = 0;
	for (const PendingMessage &pending : _pending) {
		if (pending.message.equalsIgnoreCase("birdMagpie"))
			previousBirdTimer = pending.id;
	}
	if (!waitTicks(61) || !deliverPending()) {
		error = _eventError;
		return false;
	}
	bool birdTimerRescheduled = false;
	for (const PendingMessage &pending : _pending) {
		if (pending.message.equalsIgnoreCase("birdMagpie") && pending.id != previousBirdTimer)
			birdTimerRescheduled = true;
	}
	if (!birdTimerRescheduled) {
		error.message = "The original magpie timer did not reschedule on the Mangroves walkway";
		return false;
	}
	debug(1, "Alida: the original birdMagpie timer ran and rescheduled on the Mangroves walkway");
	if (ConfMan.hasKey("alida_mangroves_transition")) {
		if (!followHotspots({"forward", "forward", "right", "right"}, "mangrovesEntrySecond", error) ||
		    !followHotspots({"forward"}, "mangrovesEntryThird", error))
			return false;
		bool waterPlaying = false;
		for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
			const ControlRecord &control = player->control();
			if (control.playing && control.mediaPath.hasSuffixIgnoreCase("mangrovesEntryThird3 wani.mov"))
				waterPlaying = true;
		}
		if (!waterPlaying || _eatSkipRelease) {
			error.message = "The original animated Mangrove scene did not resume after the custom walk";
			return false;
		}
		debug(1, "Alida: reached the third original Mangrove walkway with its water animation and input restored");
		return true;
	}
	if (!followHotspots({"right", "forward", "forward"}, "mangrovesHut4", error))
		return false;
	return verifyMangroveTables(frame, projector, error);
}

bool BootstrapHost::verifyLogbook(ScriptError &error) {
	if (!followHotspots({"right", "right", "toJunoTable", "logbook"}, "hut3LogbookInteract", error) ||
	    !clickControl("logbook", "mouseDown", error))
		return false;
	if (activeCard() != "LogbookOpen" || _runtime.global("logbook") != "1") {
		error.message = "The original logbook did not open on its first page";
		return false;
	}
	for (uint page = 2; page <= 9; ++page) {
		if (!clickControl("pageForward", "mouseDown", error))
			return false;
		if (_runtime.global("logbook") != Common::String::format("%u", page)) {
			error.message = Common::String::format("The original logbook did not open page %u", page);
			return false;
		}
	}
	if (!clickControl("pageForward", "mouseDown", error) ||
	    !clickControl("pageBack", "mouseDown", error))
		return false;
	if (_runtime.global("logbook") != "8") {
		error.message = "The original logbook did not turn back from its last page";
		return false;
	}
	if (!followHotspots({"step back", "step back left", "right"}, "hut3Entry", error))
		return false;
	debug(1, "Alida: displayed all nine original Mangrove logbook pages and returned to the hut");
	return true;
}

bool BootstrapHost::verifyMangroveDoorView(uint hut, Graphics::ManagedSurface &frame,
                                          Common::SeekableReadStream &projector, ScriptError &error) {
	const Common::String card = Common::String::format("mangrovesHut%u", hut);
	uint drawn;
	if (!waitTicks(5) || !compose(frame, projector, drawn, error))
		return false;
	const Common::String movie = card + "-2 wani.mov";
	const Graphics::Surface *water = nullptr;
	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		if (player->control().playing && player->control().mediaPath.hasSuffixIgnoreCase(movie))
			water = player->frame();
	}
	if (!water) {
		error.message = "The Mangrove walkway animation was not playing beside the hut";
		return false;
	}
	// Check real composed pixels where the previous scaling doubled the rail and its shadows.
	const int top = hut == 1 ? 234 : 241;
	const Common::Point samples[] = {{16, 22}, {132, 75}, {330, 123}, {445, 178}};
	for (const Common::Point &sample : samples) {
		byte r, g, b, actualR, actualG, actualB;
		water->format.colorToRGB(water->getPixel(sample.x, sample.y), r, g, b);
		frame.format.colorToRGB(frame.getPixel(123 + sample.x, top + sample.y), actualR, actualG, actualB);
		if (r != actualR || g != actualG || b != actualB) {
			error.message = "The Mangrove walkway movie was not aligned with the panorama";
			return false;
		}
	}
	debug(1, "Alida: rendered the Mangrove hut %u walkway animation at its original pixel positions", hut);
	if (!followHotspots({"right", "right"}, card.c_str(), error))
		return false;
	if (!waitTicks(5) || !compose(frame, projector, drawn, error))
		return false;
	if (_runtime.global("spun") != "4" || drawn < 2) {
		error.message = "The original animated Mangrove walkway was not visible before turning to the door";
		return false;
	}
	if (!followHotspots({"right"}, card.c_str(), error) || !compose(frame, projector, drawn, error))
		return false;

	Selector background;
	background.kind = "image";
	background.key = "rct";
	const int index = findControl(*_currentStack, _currentCard, -1, background);
	const Common::String door = card + "-1.jpg";
	if (index < 0 || !_currentStack->controls[index].mediaPath.hasSuffixIgnoreCase(door) || drawn != 1) {
		error.message = "A stopped walkway animation still covered the original Mangrove hut door";
		return false;
	}
	debug(1, "Alida: turning from the animated walkway to Mangrove hut %u left only the original door background", hut);
	return true;
}

bool BootstrapHost::verifyMangroveTables(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	struct Table {
		uint hut;
		const char *planet;
		const char *system;
		const char *lamp;
	};
	const Table tables[] = {
		{4, "3", "jackImagerSys1", "NEHut"},
		{3, "6", "jackImagerSys4", "SEHut"},
		{2, "12", "jackImagerSys3", "SWHut"},
		{1, "14", "jackImagerSys2", "NWHut"},
	};
	for (const Table &table : tables) {
		const Common::String hut = Common::String::format("hut%u", table.hut);
		if (table.hut == 4 || table.hut == 1) {
			if (!verifyMangroveDoorView(table.hut, frame, projector, error))
				return false;
		} else if (!clickControl("left", "mouseUp", error)) {
			return false;
		}
		if (!followHotspots({"doorHandle"}, (hut + "Entry").c_str(), error))
			return false;
		if (!(table.hut == 3 ? verifyLogbook(error) : clickControl("left", "mouseUp", error)))
			return false;
		if (!followHotspots({"toSunTable"}, (hut + "SunTableClosed").c_str(), error) ||
		    !followHotspots({"frontButton"}, (hut + "SunTableOpen").c_str(), error) ||
		    !clickControl(Common::String("planet ") + table.planet, "mouseUp", error) ||
		    !clickControl("sun switch", "mouseDown", error))
			return false;
		if (_runtime.global(table.system) != table.planet || _runtime.global(table.lamp) != "1") {
			error.message = Common::String::format("Hut %u did not set planet %s and its lamp", table.hut, table.planet);
			return false;
		}
		debug(1, "Alida: set original hut %u to planet %s and turned its lamp on", table.hut, table.planet);
		if (table.hut > 1 &&
		    (!followHotspots({"left step back", "right", "right", "doorHandle"}, Common::String::format("mangrovesHut%u", table.hut).c_str(), error) ||
		     !followHotspots({"left", "forward", "forward", "forward", "forward"},
		                     Common::String::format("mangrovesHut%u", table.hut - 1).c_str(), error)))
			return false;
	}
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: set all four original Mangrove hut tables and composed %u image or video layers", drawn);
	if (!followHotspots({"left step back", "right", "right", "doorHandle", "left", "forward", "forward"}, "mangrovesWalkFirst", error) ||
	    !followHotspots({"right", "forward", "forward", "forward", "jackLiftForward"}, "jacklift internalBottom", error) ||
	    !clickControl("MVJackliftButton", "mouseUp", error) ||
	    !followHotspots({"forward", "left", "forward", "forward"}, "jackNW", error) ||
	    !followHotspots({"left", "forward", "left", "forward"}, "jackWalkFirst", error))
		return false;
	return verifySaveRoundtrip(5, "jackWalkFirst", error);
}

bool BootstrapHost::verifyJackObservatory(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	_frame = &frame;
	_displayProjector = &projector;
	if (!followHotspots({"right", "forward", "left", "forward", "window", "down"}, "jackNEwindow dn", error))
		return false;
	for (uint tick = 0; tick < 360 && _runtime.global("Lcycle") != "3"; ++tick) {
		if (!waitTicks(1) || !deliverPending()) {
			error = _eventError;
			return false;
		}
	}
	if (_runtime.global("Lcycle") != "3") {
		error.message = "Jack's northeast window did not finish its original lamp sequence";
		return false;
	}
	debug(1, "Alida: played the complete northeast hut signal at Jack's window");

	if (!followHotspots({"step back left", "right", "right", "forward"}, "jackWalkSecond", error) ||
	    !followHotspots({"left", "forward", "forward", "forward"}, "jackWalkFifth", error) ||
	    !followHotspots({"left", "forward", "left", "left"}, "jackPuzzle interact", error) ||
	    !clickControl("jackPuzzleSwitch0", "mouseDown", error))
		return false;
	if (_runtime.global("observatory") != "1" || _runtime.global("jackPuzz") != "2") {
		error.message = "Jack's original switch did not open the way to the Observatory";
		return false;
	}
	debug(1, "Alida: solved Jack's original imager puzzle");

	if (!followHotspots({"forward", "forward"}, "jackTFlyerSeat", error) ||
	    !clickControl("TRunnerActivator", "mouseDown", error))
		return false;
	if (activeCard() != "observTFlyerSeat") {
		error.message = "The Jack T-Flyer did not arrive at the Observatory";
		return false;
	}
	uint drawn;
	if (!followHotspots({"forward"}, "observFirst", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: reached the Observatory with %u image or video layers", drawn);

	if (!followHotspots({"forward", "forward", "right", "table"}, "observTableInteract", error))
		return false;
	for (uint item = 1; item <= 11; ++item) {
		if (!followHotspots({Common::String::format("item%u", item)}, "observTableItems", error))
			return false;
		uint script;
		Common::String image;
		const Common::String language = item >= 9 ? _runtime.global("subTits") : Common::String();
		const Common::String name = Common::String::format("/ObservatoryGraphics/observTableInteract %u", item) + language + ".jpg";
		if (!scriptId(_currentStack->cards[_currentCard].object, script) ||
		    !getProperty(script, "filename of image \"rct\"", image) || !image.hasSuffixIgnoreCase(name) ||
		    !compose(frame, projector, drawn, error) || !drawn) {
			if (error.message.empty())
				error.message = Common::String::format("The Observatory table did not display item %u", item);
			return false;
		}
		if (!followHotspots({"rct"}, "observTableInteract", error))
			return false;
	}
	debug(1, "Alida: displayed all eleven original Observatory table items");
	if (!followHotspots({"leftStepBack", "left", "forward", "right", "spherin", "goSpherin"}, "observSpherinInteract", error) ||
	    !clickControl("handle", "mouseDown", error) || !compose(frame, projector, drawn, error))
		return false;
	debug(1, "Alida: played the original Observatory Spherin and composed %u image or video layers", drawn);
	return true;
}

bool BootstrapHost::verifyPrisonClues(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector, ScriptError &error) {
	if (activeCard() != "seafortsFort1First") {
		error.message = "The continuation needs the Sea Forts save";
		return false;
	}
	_frame = &frame;
	_displayProjector = &projector;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	if (!followHotspots({"forwardRight", "forward"}, "seafortsTunnel3First", error) ||
	    !followHotspots(Common::Array<Common::String>(6, "forward"), "fortPrisFirst", error) ||
	    !followHotspots({"left", "forward", "forward", "right", "door"}, "fortPrisVDoorInteract", error))
		return false;
	if (!clickControl("handle", "mouseDown", error))
		return false;
	debug(1, "Alida: used the fort prison door handle");

	if (!followHotspots({"step back left", "left", "forward", "right"}, "fortPrisFourth", error))
		return false;
	const uint32 deadline = _system.getMillis() + 30000;
	for (uint step = 2; step <= 14; ++step) {
		const Common::String previous = Common::String::format("%u", step - 1);
		const Common::String expected = Common::String::format("%u", step);
		while (_runtime.global("Lcycle") == previous && int32(_system.getMillis() - deadline) < 0) {
			if (!waitTicks(1) || !deliverPending()) {
				error = _eventError;
				return false;
			}
		}
		if (_runtime.global("Lcycle") != expected) {
			error.message = Common::String::format("The fort prison lamp did not reach sequence step %u", step);
			return false;
		}
	}
	debug(1, "Alida: completed the original timed fort prison lamp sequence");
	return true;
}

bool BootstrapHost::verifyWharfView(Graphics::ManagedSurface &frame, Common::SeekableReadStream &projector,
                                    ScriptError &error) {
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	Selector background;
	background.kind = "image";
	background.key = "rct";
	const int index = findControl(*_currentStack, _currentCard, -1, background);
	const Image::ImageDecoder *still = index < 0 ? nullptr : loadImage(_currentStack->controls[index], projector);
	if (!still) {
		error.message = "Cannot find the original opening wharf panorama";
		return false;
	}
	const Graphics::Surface &source = *still->getSurface();
	// The water player starts at (36, 220). Sky and pillars must come from the still.
	const Common::Point samples[] = {{20, 70}, {100, 100}, {320, 100}, {525, 140}, {620, 160}};
	for (const Common::Point &point : samples) {
		byte r, g, b, actualR, actualG, actualB;
		source.format.colorToRGB(source.getPixel(point.x, point.y), r, g, b);
		frame.format.colorToRGB(frame.getPixel(point.x, point.y), actualR, actualG, actualB);
		if (r != actualR || g != actualG || b != actualB) {
			error.message = Common::String::format("The opening wharf panorama was covered at %d,%d", point.x, point.y);
			return false;
		}
	}
	int target;
	if (!findHotspot("left", target, _pointerPosition, error) || !pointerMessage(target, "mouseEnter", error))
		return false;
	presentFrame(frame);
	Image::PNGDecoder hand;
	Common::Point hotspot;
	if (!CursorMan.isVisible() || cursorSelection() != "1009" || !readCursor(projector, hand, hotspot)) {
		error.message = "The original left-turn cursor was not restored after the opening movie";
		return false;
	}
	debug(1, "Alida: opening wharf shows the original sky and pillars with a visible left-turn cursor");
	return true;
}

bool BootstrapHost::openingPictureMatches(const Graphics::ManagedSurface &frame) const {
	if (activeCard() != "opening black")
		return false;
	for (const Common::SharedPtr<PlayerPlayback> &player : _players) {
		const ControlRecord &control = player->control();
		const Graphics::Surface *picture = player->frame();
		if (!control.playing || !picture || !control.object.name.equalsIgnoreCase("tempMovie"))
			continue;
		const Common::Rect &rect = control.object.bounds;
		if (rect.left || rect.top || rect.width() != picture->w || rect.height() != picture->h ||
		    rect.width() > frame.w || rect.height() > frame.h)
			return false;

		uint coloredSamples = 0;
		for (int y = 16; y < picture->h; y += 24) {
			for (int x = 16; x < picture->w; x += 24) {
				byte r, g, b, composedR, composedG, composedB;
				picture->format.colorToRGB(picture->getPixel(x, y), r, g, b);
				frame.format.colorToRGB(frame.getPixel(x, y), composedR, composedG, composedB);
				if (r != composedR || g != composedG || b != composedB)
					return false;
				if (r > 16 || g > 16 || b > 16)
					++coloredSamples;
			}
		}
		if (coloredSamples < 32)
			return false;
		if (_runtime.global("subTits") == "E")
			return true;
		// Localized opening captions are drawn in the strip below the movie.
		for (int y = rect.bottom; y < frame.h; ++y) {
			for (int x = frame.w / 4; x < frame.w * 3 / 4; x += 2) {
				byte r, g, b;
				frame.format.colorToRGB(frame.getPixel(x, y), r, g, b);
				if (r >= 192 && g >= 192 && b >= 192)
					return true;
			}
		}
		return false;
	}
	return false;
}

void BootstrapHost::updateCursor() {
	const Common::String selection = cursorSelection();
	const bool visible = !selection.equalsIgnoreCase("none");
	if (_cursor->changeRequested(selection) && visible) {
		if (!_cursorImages.contains(selection)) {
			Common::SharedPtr<CursorImage> cursor(new CursorImage);
			if (!readCursor(*_displayProjector, cursor->image, cursor->hotspot))
				cursor.reset();
			_cursorImages[selection] = cursor;
		}
		const Common::SharedPtr<CursorImage> &cursor = _cursorImages.getVal(selection);
		if (cursor) {
			// Use the original cursor pixels at window size, independent of the scene scaler.
			CursorMan.replaceCursor(*cursor->image.getSurface(), cursor->hotspot.x, cursor->hotspot.y, 0, nullptr, 0, 0);
		} else {
			CursorMan.setDefaultArrowCursor();
		}
	}
	if (CursorMan.isVisible() != visible)
		CursorMan.showMouse(visible);
}

void BootstrapHost::presentCursor() {
	if (_present && !_quit) {
		updateCursor();
		_system.updateScreen();
	}
}

void BootstrapHost::presentFrame(const Graphics::ManagedSurface &frame) {
	if (_present)
		updateCursor();
	if (_checkOpeningPicture && !_verifiedOpeningPicture && (!_present || !CursorMan.isVisible()) &&
	    openingPictureMatches(frame)) {
		_verifiedOpeningPicture = true;
		debug(1, "Alida: composed visible opening movie pixels from the decoded DVD frame (%s)", _runtime.global("subTits") == "E" ? "English" : "with subtitles");
	}
	if (!_present)
		return;
	_system.copyRectToScreen(frame.getPixels(), frame.pitch, 0, 0, frame.w, frame.h);
	_system.updateScreen();
}

bool BootstrapHost::playVisualEffect(const Common::String &command) {
	if (!_frame)
		return true;

	Common::String effect = command;
	effect.toLowercase();
	if (effect.hasPrefix("visual effect "))
		effect = effect.substr(14);
	static const struct {
		const char *name;
		uint divisor;
	} speeds[] = {{" very slow", 1}, {" slow", 2}, {" normal", 3}, {" very fast", 5}, {" fast", 4}};
	uint divisor = 3;
	for (const auto &speed : speeds) {
		if (effect.hasSuffix(speed.name)) {
			effect = effect.substr(0, effect.size() - strlen(speed.name));
			divisor = speed.divisor;
			break;
		}
	}

	const Common::Rect bounds(_frame->w, _frame->h);
	const bool dissolve = effect == "dissolve";
	const bool iris = effect == "iris open";
	const bool wipeLeft = effect == "wipe left";
	const bool wipeRight = effect == "wipe right";
	Common::Point push;
	if (effect == "push left")
		push.x = -bounds.width();
	else if (effect == "push right")
		push.x = bounds.width();
	else if (effect == "push up")
		push.y = -bounds.height();
	else if (effect == "push down")
		push.y = bounds.height();
	else if (!dissolve && !iris && !wipeLeft && !wipeRight)
		return refreshFrame(_eventError);

	Graphics::ManagedSurface before(bounds.width(), bounds.height(), _frame->format);
	before.blitFrom(*_frame);
	Graphics::ManagedSurface after(bounds.width(), bounds.height(), _frame->format);
	uint drawn;
	if (!compose(after, *_displayProjector, drawn, _eventError))
		return false;

	int rate;
	if (!parseCoordinate(_settings.getValOrDefault("effectRate"), rate))
		rate = 500;
	const uint32 duration = MAX(1, rate / int(divisor)) * (dissolve ? 2 : 1);
	const uint32 start = _system.getMillis();
	for (uint32 elapsed = 0; elapsed < duration && !_quit; elapsed = _system.getMillis() - start) {
		if (dissolve) {
			_frame->blitFrom(before);
			_frame->transBlitFrom(after, uint32(-1), false, elapsed * 255 / duration);
		} else if (iris || wipeLeft || wipeRight) {
			_frame->blitFrom(before);
			const int width = bounds.width() * elapsed / duration;
			Common::Rect reveal(width, bounds.height());
			if (iris) {
				reveal.bottom = bounds.height() * elapsed / duration;
				reveal.translate((bounds.width() - width) / 2, (bounds.height() - reveal.height()) / 2);
			} else if (wipeLeft) {
				reveal.translate(bounds.width() - width, 0);
			}
			if (!reveal.isEmpty())
				_frame->blitFrom(after, reveal, reveal);
		} else {
			const Common::Point offset(push.x * int(elapsed) / int(duration), push.y * int(elapsed) / int(duration));
			_frame->blitFrom(before, offset);
			_frame->blitFrom(after, offset - push);
		}
		presentFrame(*_frame);
		updatePlayers();
		pumpWaitEvents();
		_system.delayMillis(MIN<uint32>(duration - elapsed, 16));
	}
	_frame->blitFrom(after);
	presentFrame(*_frame);
	debugC(kDebugVerifyIntro, "Alida: completed visual effect '%s'", effect.c_str());
	return true;
}

bool BootstrapHost::refreshFrame(ScriptError &error) {
	if (!_frame)
		return true;
	if (_settings.getValOrDefault("lockScreen").equalsIgnoreCase("true")) {
		// Keep the active movie separate from the locked card background.
		Common::Array<uint> order;
		visibleControls(order, -1, true);
		bool drewVideo = false;
		const ControlRecord *caption = nullptr;
		for (uint index : order) {
			const ControlRecord &control = _currentStack->controls[index];
			drewVideo = drawPlayerFrame(*_frame, control, true) || drewVideo;
			if (control.kind == ControlKind::Image && control.object.name.equalsIgnoreCase("subtitles") &&
			    !control.mediaPath.empty() && !control.object.bounds.isEmpty())
				caption = &control;
		}
		if (caption) {
			// The subtitle is above the live movie even while the card is locked.
			// Preserve its underlying pixels for the next cue or an empty subtitle.
			if (_subtitleFrame.w != _frame->w || _subtitleFrame.h != _frame->h || _subtitleFrame.format != _frame->format)
				_subtitleFrame.create(_frame->w, _frame->h, _frame->format);
			_subtitleFrame.blitFrom(*_frame);
			uint drawn = 0;
			if (!drawImageLayer(_subtitleFrame, *caption, *_displayProjector, drawn, error))
				return false;
			presentFrame(_subtitleFrame);
			return true;
		}
		if (!drewVideo)
			return true;
	} else {
		uint drawn;
		if (!compose(*_frame, *_displayProjector, drawn, error))
			return false;
	}
	presentFrame(*_frame);
	return true;
}

void BootstrapHost::initDisplay(uint width, uint height, const Graphics::PixelFormat &format) {
	initGraphics(width, height, &format);
	const OSystem::Feature filtering = OSystem::kFeatureFilteringMode;
	// Smooth fractional enlargement of the DVD backgrounds and movies by default.
	if (!ConfMan.hasKey("filtering") && _system.hasFeature(filtering) && !_system.getFeatureState(filtering)) {
		_system.beginGFXTransaction();
		_system.setFeatureState(filtering, true);
		_system.endGFXTransaction();
	}
	debug(1, "Alida: display filtering %s", _system.getFeatureState(filtering) ? "enabled" : "disabled");
}

bool BootstrapHost::play(Common::SeekableReadStream &projector, ScriptError &error) {
	const Graphics::PixelFormat desired = Graphics::PixelFormat::createFormatRGBA32();
	const Common::Rect &stackBounds = _currentStack->header.object.bounds;
	initDisplay(stackBounds.width(), stackBounds.height(), desired);
	Graphics::ManagedSurface frame(stackBounds.width(), stackBounds.height(), _system.getScreenFormat());
	_frame = &frame;
	_displayProjector = &projector;
	_present = true;
	uint drawn;
	if (!compose(frame, projector, drawn, error))
		return false;
	_cursor.reset(new CursorScope());
	presentFrame(frame);

	Common::EventManager *events = _system.getEventManager();
	_pointerPosition = events->getMousePos();
	int hovered = -1;
	while (!_quit && !events->shouldQuit() && !events->shouldReturnToLauncher()) {
		Common::Event event;
		bool dirty = updatePlayers();
		_dispatchedPending = false;
		if (!deliverPending()) {
			error = _eventError;
			return false;
		}
		dirty = _dispatchedPending || dirty;
		bool pointerMoved = false;
		while (nextEvent(event)) {
			if (event.type == Common::EVENT_QUIT || event.type == Common::EVENT_RETURN_TO_LAUNCHER)
				return true;
			if (event.type != Common::EVENT_MOUSEMOVE && event.type != Common::EVENT_LBUTTONDOWN &&
			    event.type != Common::EVENT_LBUTTONUP)
				continue;

			const StackData *beforeStack = _currentStack;
			const uint beforeCard = _currentCard;
			pointerMoved = pointerMoved || event.type == Common::EVENT_MOUSEMOVE || _pointerPosition != event.mouse;
			_pointerPosition = event.mouse;
			if (consumeMovieClick(event)) {
				dirty = true;
				continue;
			}
			const int target = hitControl(_pointerPosition);
			if (event.type == Common::EVENT_LBUTTONDOWN && target >= 0 && isMenuButton(_currentStack->controls[target])) {
				if (!openMenu(target, error))
					return false;
				hovered = -1;
				dirty = true;
				continue;
			}
			if (event.type == Common::EVENT_LBUTTONDOWN && target >= 0 && activeCard() == "StartCard" &&
			    _currentStack->controls[target].object.name.equalsIgnoreCase("OpenGame")) {
				g_engine->loadGameDialog();
				hovered = -1;
				dirty = true;
				continue;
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
			presentFrame(frame);
		} else if (pointerMoved) {
			// The backend tracks the position even when the pointer stays in one hotspot.
			presentCursor();
		}
		_system.delayMillis(10);
	}
	return true;
}

} // namespace

MessageResult runBootstrap(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
                           Common::SeekableReadStream &projectorData, StackData &mainStack,
                           Common::Array<StackData> &substacks, bool verifyOnly, bool verifyIntro,
                           Common::String &language, ScriptError &error, SaveGameSession *&saveSession,
                           Common::SeekableReadStream *startupSave) {
	BootstrapHost host(system, root, projector, mainStack, substacks);
	const MessageResult result = host.start(error);
	language = host.language();
	debug(1, "Alida: initial script state direction='%s', ambienceOff='%s'",
	      host.direction().c_str(), host.ambience().c_str());
	debug(1, "Alida: active startup card '%s'", host.activeCard().c_str());
	if (result != MessageResult::Handled)
		return result;

	if (startupSave) {
		if (!static_cast<SaveGameSession &>(host).loadGame(*startupSave, error))
			return MessageResult::Failed;
		debug(1, "Alida: launcher restored card '%s' with selectors '%s'", host.activeCard().c_str(), host.selectors().c_str());
		if (verifyOnly) {
			const bool verifyMoon = debugChannelSet(-1, kDebugVerifyMoon);
			const bool verifyConal = debugChannelSet(-1, kDebugVerifyConal);
			const bool verifyTurret = debugChannelSet(-1, kDebugVerifyTurret);
			const bool verifyPrison = debugChannelSet(-1, kDebugVerifyPrisonEnding);
			const bool verifySnapshot = debugChannelSet(-1, kDebugVerifyExactSave);
			const bool verifyBud = debugChannelSet(-1, kDebugVerifyBud);
			const bool verifyMenus = debugChannelSet(-1, kDebugVerifyMenus);
			const bool verifyVaultFinales = debugChannelSet(-1, kDebugVerifyVaultFinales);
			const bool verifyAlphabeter = debugChannelSet(-1, kDebugVerifyAlphabeter);
			if (!verifyMoon && !verifyConal && !verifyTurret && !verifyPrison && !verifySnapshot && !verifyBud &&
			    !verifyMenus && !verifyVaultFinales && !verifyAlphabeter &&
			    !debugChannelSet(-1, kDebugVerifyRoute))
				return MessageResult::Handled;
			const Common::Rect bounds = host.stackBounds();
			Graphics::ManagedSurface frame(bounds.width(), bounds.height(), Graphics::PixelFormat::createFormatRGBA32());
			saveSession = &host;
			bool passed;
			if (verifyMenus)
				passed = host.verifyMenus(frame, projectorData, error);
			else if (verifyVaultFinales)
				passed = host.verifyVaultFinales(frame, projectorData, error);
			else if (verifyAlphabeter)
				passed = host.verifyAlphabeter(frame, projectorData, error);
			else if (host.activeCard() == "wharfSouth" && verifySnapshot)
				passed = host.verifyExactSave(frame, projectorData, error);
			else if (host.activeCard() == "GibsMill-trunner" && verifyBud)
				passed = host.verifyBud(frame, projectorData, error);
			else if (host.activeCard() == "underWalkContrllr" && verifyBud)
				passed = host.verifyBudShaft(frame, projectorData, error);
			else if (host.activeCard() == "GibsMill-trunner" && verifyMoon && ConfMan.getInt("save_slot") == 9)
				passed = host.verifyPotAccess(frame, projectorData, error);
			else if (host.activeCard() == "GibsMill-trunner" && verifyMoon)
				passed = host.verifyPeghead(frame, projectorData, error);
			else if (host.activeCard() == "BchamberSecond" && verifyMoon)
				passed = host.verifyFretPuzzle(frame, projectorData, error);
			else if (host.activeCard() == "wharfSouth" && verifyTurret)
				passed = host.verifyTurretMarbles(frame, projectorData, error);
			else if (host.activeCard() == "wharfSouth" && verifyConal)
				passed = host.verifyArinVault(frame, projectorData, error) && host.approachStrummer(error);
			else if (host.activeCard() == "studyTflyer" && verifyPrison)
				passed = host.verifyStudyPrison(frame, projectorData, error);
			else if (host.activeCard() == "studyTflyer" && verifyMoon)
				passed = host.verifyConservatoryModel(frame, projectorData, error);
			else if (host.activeCard() == "wharfSouth" && verifyMoon)
				passed = host.verifyMoonPuzzle(frame, projectorData, error);
			else if (host.activeCard() == "wharfSouth")
				passed = host.verifyLightPuzzle(frame, projectorData, error);
			else if (host.activeCard() == "planetCentre" && verifyMoon && ConfMan.getInt("save_slot") == 11)
				passed = host.verifyGoodEnding(frame, projectorData, error);
			else if (host.activeCard() == "planetCentre" && verifyMoon)
				passed = host.verifyPlanetPots(frame, projectorData, error);
			else if (host.activeCard() == "planetCentre")
				passed = host.verifyPlanetFlyer(frame, projectorData, error);
			else if (host.activeCard() == "jackWalkFirst" && ConfMan.getInt("save_slot") == 5)
				passed = host.verifyJackObservatory(frame, projectorData, error);
			else if (host.activeCard() == "jackWalkFirst")
				passed = host.verifyJackAndLift(frame, projectorData, error);
			else
				passed = host.verifyPrisonClues(frame, projectorData, error);
			saveSession = nullptr;
			return passed ? MessageResult::Handled : MessageResult::Failed;
		}
	}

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
		saveSession = &host;
		const bool verified = !verifyIntro || host.verifyNewGame(frame, projectorData, error);
		saveSession = nullptr;
		return verified ? MessageResult::Handled : MessageResult::Failed;
	}

	saveSession = &host;
	const bool played = host.play(projectorData, error);
	saveSession = nullptr;
	return played ? MessageResult::Handled : MessageResult::Failed;
}

} // namespace Alida
