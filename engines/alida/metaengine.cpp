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
#include "alida/projector.h"
#include "alida/script.h"
#include "base/plugins.h"
#include "common/config-manager.h"
#include "common/debug.h"
#include "common/fs.h"
#include "common/hashmap.h"
#include "common/memstream.h"
#include "common/ptr.h"
#include "common/savefile.h"
#include "common/stream.h"
#include "common/textconsole.h"
#include "engines/advancedDetector.h"
#include "engines/engine.h"

namespace Alida {

class AlidaEngine : public Engine {
public:
	explicit AlidaEngine(OSystem *system) : Engine(system) {}

	bool hasFeature(EngineFeature feature) const override {
		return feature == kSupportsSavingDuringRuntime || feature == kSupportsLoadingDuringRuntime ||
		       feature == kSupportsReturnToLauncher;
	}

	bool canSaveGameStateCurrently(Common::U32String *msg = nullptr) override {
		return _saveSession && _saveSession->canSaveGame();
	}

	bool canLoadGameStateCurrently(Common::U32String *msg = nullptr) override {
		return _saveSession && _saveSession->canLoadGame();
	}

	Common::Error saveGameStream(Common::WriteStream *stream, bool isAutosave) override {
		if (!canSaveGameStateCurrently())
			return Common::kWritingFailed;
		ScriptError error;
		Common::MemoryWriteStreamDynamic payload(DisposeAfterUse::YES);
		if (!_saveSession->saveGame(payload, error))
			return Common::Error(Common::kWritingFailed, error.message);
		if (stream->write(payload.getData(), payload.size()) != payload.size())
			return Common::kWritingFailed;
		return Common::kNoError;
	}

	Common::Error loadGameStream(Common::SeekableReadStream *stream) override {
		if (!canLoadGameStateCurrently())
			return Common::kReadingFailed;
		ScriptError error;
		if (!_saveSession->loadGame(*stream, error))
			return Common::Error(Common::kReadingFailed, error.message);
		return Common::kNoError;
	}

	Common::Error run() override {
		const Common::FSNode root(ConfMan.getPath("path"));
		const Common::FSNode exe = root.getChild("Alida Game").getChild("Alida.exe");
		Common::ScopedPtr<Common::SeekableReadStream> stream(exe.createReadStream());
		StackHeader stack;
		if (!stream || !readProjector(*stream, stack)) {
			warning("Alida: could not read the MetaCard projector in Alida.exe");
			return Common::Error(Common::kReadingFailed, "Could not read the MetaCard projector in Alida.exe");
		}

		Common::Array<Handler> handlers;
		if (!indexHandlers(stack.object.script, handlers)) {
			warning("Alida: could not index the root MetaCard script (%u bytes)", stack.object.script.size());
			return Common::Error(Common::kReadingFailed, "Could not index the root MetaCard script");
		}

		debug(1, "Alida: projector stack %u at %lld, %dx%d, %u script bytes, %u handlers",
		      stack.object.id, (long long)stack.offset, stack.object.bounds.width(), stack.object.bounds.height(), stack.object.script.size(), handlers.size());

		Common::Array<CardRecord> cards;
		int64 controlOffset;
		if (!readCards(*stream, stack, cards, controlOffset)) {
			warning("Alida: could not read the MetaCard card records");
			return Common::Error(Common::kReadingFailed, "Could not read the MetaCard card records");
		}

		uint controlReferences = 0;
		for (const CardRecord &card : cards)
			controlReferences += card.controlIds.size();
		debug(1, "Alida: read %u cards and %u control references; control data starts at %lld",
		      cards.size(), controlReferences, (long long)controlOffset);
		Common::Array<ControlRecord> controls;
		if (!readControls(*stream, controlOffset, controls))
			return Common::Error(Common::kReadingFailed, "Could not read the MetaCard controls");

		Common::HashMap<uint32, uint> topLevelControls;
		for (uint i = 0; i < controls.size(); ++i) {
			if (controls[i].parentIndex < 0)
				topLevelControls[controls[i].object.id] = i;
		}

		uint missing = 0;
		for (const CardRecord &card : cards) {
			for (uint32 id : card.controlIds) {
				if (!topLevelControls.contains(id))
					++missing;
			}
		}

		debug(1, "Alida: read %u controls; %u card control references unresolved", controls.size(), missing);
		Common::Array<StackData> substacks;
		if (!readSubstacks(*stream, stack.charset, substacks)) {
			warning("Alida: could not read the MetaCard substacks");
			return Common::Error(Common::kReadingFailed, "Could not read the MetaCard substacks");
		}

		uint subCards = 0;
		uint subControls = 0;
		for (const StackData &substack : substacks) {
			subCards += substack.cards.size();
			subControls += substack.controls.size();
		}
		debug(1, "Alida: read %u substacks, %u cards and %u controls in substacks",
		      substacks.size(), subCards, subControls);

		if (debugChannelSet(-1, kDebugVerifyLibrary))
			return verifyMediaLibrary(root) && !missing ? Common::kNoError : Common::kReadingFailed;

		if (debugChannelSet(-1, kDebugVerifyData)) {
			const bool mediaPassed = verifyMedia(root);
			const bool embeddedPassed = verifyEmbeddedImages(*stream, controls);
			return mediaPassed && embeddedPassed && !missing ? Common::kNoError : Common::kReadingFailed;
		}

		StackData mainStack;
		mainStack.header = Common::move(stack);
		mainStack.cards = Common::move(cards);
		mainStack.controls = Common::move(controls);

		ScriptError error;
		Common::String language;
		const bool verifyRoute = debugChannelSet(-1, kDebugVerifyRoute) || debugChannelSet(-1, kDebugVerifyMoon) ||
		                         debugChannelSet(-1, kDebugVerifyConal) || debugChannelSet(-1, kDebugVerifyTurret) ||
		                         debugChannelSet(-1, kDebugVerifyPrisonEnding) || debugChannelSet(-1, kDebugVerifyExactSave) ||
		                         debugChannelSet(-1, kDebugVerifyBud) || debugChannelSet(-1, kDebugVerifyMenus) ||
		                         debugChannelSet(-1, kDebugVerifyVaultFinales) || debugChannelSet(-1, kDebugVerifyAlphabeter);
		const bool verifyIntro = debugChannelSet(-1, kDebugVerifyIntro) || verifyRoute || debugChannelSet(-1, kDebugVerifySave);
		const bool verifyLoad = debugChannelSet(-1, kDebugVerifyLoad) ||
		                        (verifyRoute && ConfMan.hasKey("save_slot") && ConfMan.getInt("save_slot") >= 0);
		const bool verifyStartup = verifyIntro || verifyLoad || debugChannelSet(-1, kDebugVerifyStartup);
		Common::ScopedPtr<Common::InSaveFile> startupSave;
		if ((!verifyStartup || verifyLoad) && ConfMan.hasKey("save_slot") && ConfMan.getInt("save_slot") >= 0) {
			startupSave.reset(_saveFileMan->openForLoading(getSaveStateName(ConfMan.getInt("save_slot"))));
			if (!startupSave)
				return Common::kReadingFailed;
			ExtendedSavegameHeader header;
			if (MetaEngine::readSavegameHeader(startupSave.get(), &header))
				setTotalPlayTime(header.playtime);
			if (!startupSave->seek(0))
				return Common::kReadingFailed;
		}
		const MessageResult startup = runBootstrap(*_system, root, exe, *stream, mainStack,
		                                            substacks, verifyStartup, verifyIntro, language, error, _saveSession, startupSave.get());
		debug(1, "Alida: startup selected DVD language '%s'", language.c_str());
		if (startup == MessageResult::Failed)
			debug(1, "Alida: startup stopped in %s at line %u: %s", error.handler.c_str(), error.line, error.message.c_str());

		if (verifyStartup) {
			// The driver checks the logged milestone. Avoid a modal error
			// dialog when running the original data under SDL dummy.
			return Common::kNoError;
		}

		if (shouldQuit())
			return Common::kNoError;
		if (startup == MessageResult::Failed)
			return Common::Error(Common::kUnsupportedGameidError,
			                     Common::String::format("%s, line %u: %s", error.handler.c_str(), error.line, error.message.c_str()));
		return startup == MessageResult::Handled ? Common::kNoError : Common::kUnsupportedGameidError;
	}

private:
	SaveGameSession *_saveSession = nullptr;
};

class AlidaMetaEngine : public AdvancedMetaEngine<ADGameDescription> {
public:
	const char *getName() const override { return "alida"; }

	Common::Error createInstance(OSystem *system, Engine **engine, const ADGameDescription *description) const override {
		*engine = new AlidaEngine(system);
		return Common::kNoError;
	}
};

} // namespace Alida

#if PLUGIN_ENABLED_DYNAMIC(ALIDA)
REGISTER_PLUGIN_DYNAMIC(ALIDA, PLUGIN_TYPE_ENGINE, Alida::AlidaMetaEngine);
#else
REGISTER_PLUGIN_STATIC(ALIDA, PLUGIN_TYPE_ENGINE, Alida::AlidaMetaEngine);
#endif
