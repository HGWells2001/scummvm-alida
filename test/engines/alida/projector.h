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

#include <cxxtest/TestSuite.h>

#include "common/endian.h"
#include "common/memstream.h"
#include "engines/alida/projector.h"

class AlidaProjectorTestSuite : public CxxTest::TestSuite {
	static const uint kSectionStart = 0x200;
	static const uint kStackStart = 0x240;

	void makeProjector(byte (&data)[1024]) {
		memset(data, 0, sizeof(data));
		memcpy(data, "MZ", 2);
		WRITE_LE_UINT32(data + 60, 0x40);
		memcpy(data + 0x40, "PE\0\0", 4);
		WRITE_LE_UINT16(data + 0x44, 0x14c);
		WRITE_LE_UINT16(data + 0x46, 1);
		WRITE_LE_UINT16(data + 0x54, 2);
		WRITE_LE_UINT16(data + 0x58, 0x10b);
		WRITE_LE_UINT32(data + 0x6a, kSectionStart - 0x100);
		WRITE_LE_UINT32(data + 0x6e, 0x100);

		const char signature[] = "#!/bin/sh\n# MetaCard 2.4 stack\n";
		memcpy(data + 0x110, signature, sizeof(signature) - 1);
		memcpy(data + kStackStart, signature, sizeof(signature) - 1);
		byte *root = data + kStackStart + 255;
		root[1] = 2;  // Standalone stack
		root[4] = 3;  // Unencrypted stack object
		WRITE_BE_UINT32(root + 5, 42);
		WRITE_BE_UINT16(root + 9, 2);
		root[11] = 'X';
		WRITE_BE_UINT16(root + 21, 0x0100); // Long script follows the rectangle
		WRITE_BE_UINT16(root + 27, 640);
		WRITE_BE_UINT16(root + 29, 420);
		WRITE_BE_UINT32(root + 31, 5);
		memcpy(root + 35, "test", 4);
	}

public:
	void testReadsOverlayWithLongScript() {
		byte data[1024];
		makeProjector(data);
		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader result;

		TS_ASSERT(Alida::readProjector(stream, result));
		TS_ASSERT_EQUALS(result.offset, kStackStart);
		TS_ASSERT_EQUALS(result.id, 42U);
		TS_ASSERT_EQUALS(result.name, "X");
		TS_ASSERT_EQUALS(result.bounds.width(), 640);
		TS_ASSERT_EQUALS(result.bounds.height(), 420);
		TS_ASSERT_EQUALS(result.script, "test");
	}

	void testPassesCustomPropertiesBeforeLongScript() {
		byte data[1024];
		makeProjector(data);
		byte *root = data + kStackStart + 255;
		memmove(root + 41, root + 31, 9);
		WRITE_BE_UINT16(root + 21, 0x8100);
		WRITE_BE_UINT32(root + 31, 1);
		root[35] = 2;
		root[36] = 'x';
		WRITE_BE_UINT16(root + 38, 1);
		root[40] = 'v';

		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader result;
		TS_ASSERT(Alida::readProjector(stream, result));
		TS_ASSERT_EQUALS(result.script, "test");
	}

	void testRejectsSignatureInsidePESection() {
		byte data[1024];
		makeProjector(data);
		data[kStackStart] = 0;
		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader result;
		TS_ASSERT(!Alida::readProjector(stream, result));
	}

	void testRejectsTruncatedAndUnterminatedScript() {
		byte data[1024];
		makeProjector(data);
		Common::MemoryReadStream truncated(data, kStackStart + 255 + 38);
		Alida::StackHeader result;
		result.id = 99;
		TS_ASSERT(!Alida::readProjector(truncated, result));
		TS_ASSERT_EQUALS(result.id, 99U);

		data[kStackStart + 255 + 39] = '!';
		Common::MemoryReadStream unterminated(data, sizeof(data));
		TS_ASSERT(!Alida::readProjector(unterminated, result));
	}

	void testRejectsOversizedPESection() {
		byte data[1024];
		makeProjector(data);
		WRITE_LE_UINT32(data + 0x6a, 0xffffffff);
		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader result;
		TS_ASSERT(!Alida::readProjector(stream, result));
	}
};
