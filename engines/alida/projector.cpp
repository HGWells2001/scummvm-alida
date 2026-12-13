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

#include "alida/projector.h"

#include "common/array.h"
#include "common/stream.h"

namespace Alida {

namespace {

const char kMetaCardSignature[] = "#!/bin/sh\n# MetaCard 2.4 stack\n";
const uint kStackHeaderSize = 255;

bool canRead(Common::SeekableReadStream &file, uint32 count) {
	return !file.err() && !file.eos() && file.pos() >= 0 &&
	       file.pos() <= file.size() && count <= file.size() - file.pos();
}

bool skip(Common::SeekableReadStream &file, uint32 count) {
	return canRead(file, count) && file.seek(count, SEEK_CUR);
}

bool readLegacyString(Common::SeekableReadStream &file, Common::String &value, bool wideLength = false) {
	if (!canRead(file, wideLength ? 4 : 2))
		return false;

	const uint32 length = wideLength ? file.readUint32BE() : file.readUint16BE();
	if (!length) {
		value.clear();
		return !file.err();
	}

	if (!canRead(file, length))
		return false;

	Common::Array<char> data(length);
	if (file.read(data.data(), length) != length || data.back() != 0)
		return false;

	value = Common::String(data.data(), length - 1);
	return true;
}

bool skipProperties(Common::SeekableReadStream &file) {
	if (!canRead(file, 4))
		return false;

	const uint32 descriptor = file.readUint32BE();
	if (descriptor & 0x80000000)
		return false; // Encrypted property data.
	const bool longValues = (descriptor & 0x40000000) != 0;
	const uint32 count = descriptor & 0x3fffffff;
	for (uint32 i = 0; i < count; ++i) {
		if (!canRead(file, 1))
			return false;
		const byte keyLength = file.readByte();
		if (!skip(file, keyLength) || !canRead(file, longValues ? 4 : 2))
			return false;
		const uint32 valueLength = longValues ? file.readUint32BE() : file.readUint16BE();
		if (!skip(file, valueLength))
			return false;
	}
	return true;
}

int64 findOverlay(Common::SeekableReadStream &file) {
	if (!file.seek(0) || !canRead(file, 64) || file.readUint16LE() != 0x5a4d)
		return -1;

	file.seek(60);
	const uint32 peOffset = file.readUint32LE();
	if (peOffset < 64 || !file.seek(peOffset) || !canRead(file, 24) ||
	    file.readUint32LE() != 0x4550 || file.readUint16LE() != 0x14c)
		return -1;

	const uint16 sectionCount = file.readUint16LE();
	file.seek(12, SEEK_CUR);
	const uint16 optionalSize = file.readUint16LE();
	file.seek(2, SEEK_CUR);
	if (!sectionCount || sectionCount > 96 || optionalSize < 2 ||
	    !canRead(file, optionalSize) || file.readUint16LE() != 0x10b ||
	    !skip(file, optionalSize - 2) || !canRead(file, sectionCount * 40))
		return -1;

	int64 overlay = file.pos() + sectionCount * 40;
	for (uint i = 0; i < sectionCount; ++i) {
		file.seek(16, SEEK_CUR);
		const uint32 size = file.readUint32LE();
		const uint32 offset = file.readUint32LE();
		file.seek(16, SEEK_CUR);

		if (!size)
			continue;

		const int64 end = (int64)offset + size;
		if (end > file.size())
			return -1;
		if (end > overlay)
			overlay = end;
	}
	return file.err() ? -1 : overlay;
}

bool readObjectHeader(Common::SeekableReadStream &file, ObjectHeader &object) {
	if (!canRead(file, 4))
		return false;
	object.id = file.readUint32BE();

	Common::String unused;
	if (!readLegacyString(file, object.name) || !canRead(file, 4))
		return false;
	object.flags = file.readUint32BE();
	const uint32 flags = object.flags;
	if ((flags & (1u << 3)) && !skip(file, 4))
		return false;
	if ((flags & (1u << 4)) && !readLegacyString(file, object.script))
		return false;

	if (!canRead(file, 4))
		return false;
	file.readUint16BE(); // Display flags
	const uint16 colors = file.readUint16BE();
	for (uint i = 0; i < colors; ++i) {
		if (!skip(file, 6) || !readLegacyString(file, unused))
			return false;
	}

	if (!canRead(file, 2))
		return false;
	const uint16 patterns = file.readUint16BE();
	if (!skip(file, (patterns & 0x0f) * 4) || !canRead(file, 8))
		return false;

	const int16 x = file.readSint16BE();
	const int16 y = file.readSint16BE();
	const uint16 width = file.readUint16BE();
	const uint16 height = file.readUint16BE();
	if (!width || !height || (int)x + width > 32767 || (int)y + height > 32767)
		return false;
	object.bounds = Common::Rect(x, y, x + width, y + height);

	if ((patterns & 0x8000) && !skipProperties(file))
		return false;
	if (patterns & 0x0010) // Extended object data is not supported yet.
		return false;
	if ((patterns & 0x4000) && !skip(file, 1))
		return false;
	if ((patterns & 0x2000) && !skip(file, 1))
		return false;
	if ((patterns & 0x1000) && !readLegacyString(file, unused))
		return false;
	if ((patterns & 0x0800) && !skip(file, 2))
		return false;
	if ((patterns & 0x0400) && !skip(file, 1))
		return false;
	if ((patterns & 0x0100) && !readLegacyString(file, object.script, true))
		return false;

	if ((patterns & 0x0020) && !skip(file, 1))
		return false;
	return !file.err();
}

bool readStackHeader(Common::SeekableReadStream &file, int64 offset, StackHeader &header) {
	if (!file.seek(offset + kStackHeaderSize) || !canRead(file, 4))
		return false;

	header.offset = offset;
	header.charset = file.readByte();
	const byte kind = file.readByte();
	Common::String unused;
	if (kind != 2 || !readLegacyString(file, unused) || !canRead(file, 1) || file.readByte() != 3 ||
	    !readObjectHeader(file, header.object))
		return false;

	header.bodyOffset = file.pos();
	return true;
}

bool skipNamedProperties(Common::SeekableReadStream &file) {
	Common::String ignored;
	while (canRead(file, 1)) {
		if (file.readByte() != 24)
			return file.seek(-1, SEEK_CUR);
		if (!readLegacyString(file, ignored) || !skipProperties(file))
			return false;
	}
	return false;
}

bool seekToCards(Common::SeekableReadStream &file, const StackHeader &stack) {
	if (!file.seek(stack.bodyOffset) || !skip(file, 8))
		return false;

	const uint32 flags = stack.object.flags;
	Common::String ignored;
	if ((flags & (1u << 25)) && !readLegacyString(file, ignored))
		return false; // Title
	if (flags & (1u << 21)) {
		if (!canRead(file, 2))
			return false;
		const uint16 decorations = file.readUint16BE();
		if ((decorations & 0x8020) == 0x0020 && !skip(file, 4))
			return false; // Custom window shape
	}
	if ((flags & (1u << 24)) && !skip(file, 8))
		return false; // Size limits
	if (!readLegacyString(file, ignored) || !canRead(file, 2))
		return false; // Externals and font table size

	const uint16 fonts = file.readUint16BE();
	for (uint i = 0; i < fonts; ++i) {
		if (!skip(file, 4) || !readLegacyString(file, ignored))
			return false;
	}
	if ((flags & (1u << 31)) && !readLegacyString(file, ignored))
		return false; // External stacks
	if ((flags & (1u << 17)) && !readLegacyString(file, ignored))
		return false; // Menu bar
	if (flags & (1u << 5)) {
		for (uint i = 0; i < 3; ++i) {
			if (!skip(file, 6) || !readLegacyString(file, ignored))
				return false;
		}
		if (!skip(file, 1))
			return false;
	}
	return skipNamedProperties(file);
}

} // namespace

bool readProjector(Common::SeekableReadStream &file, StackHeader &header) {
	const int64 overlay = findOverlay(file);
	if (overlay < 0 || !file.seek(overlay))
		return false;

	const uint32 length = MIN<int64>(65536, file.size() - overlay);
	const uint signatureLength = sizeof(kMetaCardSignature) - 1;
	if (length < signatureLength)
		return false;

	Common::Array<char> scan(length);
	if (file.read(scan.data(), length) != length)
		return false;

	for (uint i = 0; i <= length - signatureLength; ++i) {
		if (memcmp(scan.data() + i, kMetaCardSignature, signatureLength) != 0)
			continue;

		StackHeader candidate;
		if (readStackHeader(file, overlay + i, candidate)) {
			header = candidate;
			return true;
		}
	}
	return false;
}

bool readCards(Common::SeekableReadStream &file, const StackHeader &stack,
               Common::Array<CardRecord> &cards, int64 &controlOffset) {
	if (stack.bodyOffset <= stack.offset || !seekToCards(file, stack))
		return false;

	Common::Array<CardRecord> found;
	while (canRead(file, 1)) {
		const int64 offset = file.pos();
		if (file.readByte() != 4) {
			if (found.empty())
				return false;

			controlOffset = offset;
			cards = Common::move(found);
			return true;
		}

		CardRecord card;
		if (!readObjectHeader(file, card.object) || !skipNamedProperties(file))
			return false;

		while (canRead(file, 1)) {
			if (file.readByte() != 7) {
				if (!file.seek(-1, SEEK_CUR))
					return false;
				break;
			}
			if (!canRead(file, 4))
				return false;
			card.controlIds.push_back(file.readUint32BE());
		}
		found.push_back(Common::move(card));
	}
	return false;
}

} // namespace Alida
