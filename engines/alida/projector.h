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

#include "common/array.h"
#include "common/rect.h"
#include "common/str.h"

namespace Common {
class SeekableReadStream;
}

namespace Alida {

struct ObjectHeader {
	uint32 id = 0;
	uint32 flags = 0;
	uint16 extraFlags = 0;
	uint16 colorCount = 0;
	Common::String name;
	Common::Rect bounds;
	Common::String script;
};

struct StackHeader {
	int64 offset = 0;
	int64 bodyOffset = 0;
	byte charset = 0;
	ObjectHeader object;
};

struct CardRecord {
	ObjectHeader object;
	Common::Array<uint32> controlIds;
};

enum class ControlKind : byte {
	Group = 5,
	Button = 8,
	Field = 10,
	Image = 14,
	Graphic = 18,
	Player = 23
};

struct ControlRecord {
	bool contains(const Common::Point &point) const;

	ObjectHeader object;
	ControlKind kind = ControlKind::Group;
	int parentIndex = -1;
	int64 offset = 0;
	Common::String mediaPath;
	Common::String menuText;
	Common::String fieldText;
	Common::Point hotspot;
	Common::Array<Common::Point> graphicPolygon;
	bool graphicEllipse = false;
	int64 imageOffset = 0;
	uint32 imageSize = 0;
	uint16 playLoudness = 100;
	bool playing = false;
	bool looping = false;
	uint32 currentTime = 0;
	uint32 startTime = 0;
	uint32 endTime = 0;
	bool playSelection = false;
	byte blendLevel = 0;
};

struct StackData {
	StackHeader header;
	Common::Array<CardRecord> cards;
	Common::Array<ControlRecord> controls;
};

// Reads the root object of an unencrypted MetaCard 2.4 Windows projector.
bool readProjector(Common::SeekableReadStream &file, StackHeader &header);

// Reads the consecutive card records before the root stack's control data.
bool readCards(Common::SeekableReadStream &file, const StackHeader &stack,
               Common::Array<CardRecord> &cards, int64 &controlOffset);

// Reads controls and groups, leaving the stream at the following stack or end tag.
bool readControls(Common::SeekableReadStream &file, int64 offset, Common::Array<ControlRecord> &controls);

// Reads the remaining stacks at the current stream position.
bool readSubstacks(Common::SeekableReadStream &file, byte charset, Common::Array<StackData> &substacks);

} // namespace Alida

#endif
