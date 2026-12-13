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

#ifndef ALIDA_PROJECTOR_H
#define ALIDA_PROJECTOR_H

#include "common/rect.h"
#include "common/str.h"

namespace Common {
class SeekableReadStream;
}

namespace Alida {

struct StackHeader {
	int64 offset = 0;
	uint32 id = 0;
	byte charset = 0;
	Common::String name;
	Common::Rect bounds;
	Common::String script;
};

// Reads the root object of an unencrypted MetaCard 2.4 Windows projector.
bool readProjector(Common::SeekableReadStream &file, StackHeader &header);

} // namespace Alida

#endif
