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

#ifndef ALIDA_BOOTSTRAP_H
#define ALIDA_BOOTSTRAP_H

#include "alida/projector.h"
#include "alida/script_runtime.h"

class OSystem;

namespace Common {
class FSNode;
class WriteStream;
}

namespace Alida {

class SaveGameSession {
public:
	virtual ~SaveGameSession() = default;
	virtual bool canSaveGame() const = 0;
	virtual bool canLoadGame() const = 0;
	virtual bool saveGame(Common::WriteStream &stream, ScriptError &error) = 0;
	virtual bool loadGame(Common::SeekableReadStream &stream, ScriptError &error) = 0;
};

// Sends the original preOpenStack message to the projector's root stack.
MessageResult runBootstrap(OSystem &system, const Common::FSNode &root, const Common::FSNode &projector,
                           Common::SeekableReadStream &projectorData, StackData &mainStack,
                           Common::Array<StackData> &substacks, bool verifyOnly, bool verifyIntro,
                           Common::String &language, ScriptError &error, SaveGameSession *&saveSession,
                           Common::SeekableReadStream *startupSave);

} // namespace Alida

#endif
