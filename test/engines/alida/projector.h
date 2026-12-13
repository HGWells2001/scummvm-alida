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

	uint addCard(byte (&data)[1024], uint offset, uint32 id, uint32 control) {
		data[offset] = 4;
		byte *object = data + offset + 1;
		WRITE_BE_UINT32(object, id);
		WRITE_BE_UINT16(object + 20, 320);
		WRITE_BE_UINT16(object + 22, 200);
		object[24] = 7;
		WRITE_BE_UINT32(object + 25, control);
		return offset + 30;
	}

public:
	void testLoadsConsecutiveCardsAndControlReferences() {
		byte data[1024];
		makeProjector(data);
		const uint firstOffset = kStackStart + 255 + 40 + 12;
		const uint secondOffset = addCard(data, firstOffset, 100, 800);
		const uint end = addCard(data, secondOffset, 101, 801);
		data[end] = 14; // Following image record

		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader stack;
		Common::Array<Alida::CardRecord> cards;
		int64 controlOffset = -1;
		TS_ASSERT(Alida::readProjector(stream, stack));
		TS_ASSERT(Alida::readCards(stream, stack, cards, controlOffset));
		TS_ASSERT_EQUALS(cards.size(), 2U);
		TS_ASSERT_EQUALS(controlOffset, end);
		if (cards.size() == 2) {
			TS_ASSERT_EQUALS(cards[0].object.id, 100U);
			TS_ASSERT_EQUALS(cards[1].object.id, 101U);
			TS_ASSERT_EQUALS(cards[0].controlIds.size(), 1U);
			if (cards[0].controlIds.size() == 1)
				TS_ASSERT_EQUALS(cards[0].controlIds[0], 800U);
		}
	}

	void testRejectsTruncatedCardReference() {
		byte data[1024];
		makeProjector(data);
		const uint firstOffset = kStackStart + 255 + 40 + 12;
		const uint end = addCard(data, firstOffset, 100, 800);
		Common::MemoryReadStream stream(data, end - 2);
		Alida::StackHeader stack;
		Common::Array<Alida::CardRecord> cards;
		int64 controlOffset = -1;
		TS_ASSERT(Alida::readProjector(stream, stack));
		TS_ASSERT(!Alida::readCards(stream, stack, cards, controlOffset));
		TS_ASSERT(cards.empty());
		TS_ASSERT_EQUALS(controlOffset, -1);
	}

	void testReadsGroupContainingEmbeddedImage() {
		byte data[96] = {};
		data[0] = 5; // Group, empty record header
		WRITE_BE_UINT32(data + 1, 100);
		data[25] = 14; // Image
		WRITE_BE_UINT32(data + 26, 101);
		WRITE_BE_UINT32(data + 32, 3u << 17);
		WRITE_BE_UINT32(data + 50, 4);
		data[54] = 137;
		data[66] = 6; // Group end
		data[67] = 3; // Substack follows

		Common::MemoryReadStream stream(data, sizeof(data));
		Common::Array<Alida::ControlRecord> controls;
		TS_ASSERT(Alida::readControls(stream, 0, controls));
		TS_ASSERT_EQUALS(controls.size(), 2U);
		if (controls.size() == 2) {
			TS_ASSERT_EQUALS(controls[0].parentIndex, -1);
			TS_ASSERT_EQUALS(controls[1].parentIndex, 0);
			TS_ASSERT_EQUALS(controls[1].object.id, 101U);
			TS_ASSERT_EQUALS(controls[1].imageOffset, 54);
			TS_ASSERT_EQUALS(controls[1].imageSize, 4U);
		}
	}

	void testReadsPolygonAndOvalHitRegions() {
		byte data[90] = {};
		data[0] = 18; // Polygon
		WRITE_BE_UINT32(data + 1, 200);
		WRITE_BE_UINT32(data + 7, 2);
		WRITE_BE_UINT16(data + 21, 100);
		WRITE_BE_UINT16(data + 23, 100);
		const uint pointCountOffset = 35;
		WRITE_BE_UINT16(data + pointCountOffset, 4);
		const uint vertices[] = {10, 10, 90, 10, 10, 90, 10, 10};
		for (uint i = 0; i < ARRAYSIZE(vertices); ++i)
			WRITE_BE_UINT16(data + pointCountOffset + 2 + i * 2, vertices[i]);

		const uint oval = 53;
		data[oval] = 18;
		WRITE_BE_UINT32(data + oval + 1, 201);
		WRITE_BE_UINT32(data + oval + 7, 4);
		WRITE_BE_UINT16(data + oval + 21, 100);
		WRITE_BE_UINT16(data + oval + 23, 80);
		WRITE_BE_UINT16(data + oval + 31, 360);

		Common::MemoryReadStream stream(data, sizeof(data));
		Common::Array<Alida::ControlRecord> controls;
		TS_ASSERT(Alida::readControls(stream, 0, controls));
		TS_ASSERT_EQUALS(controls.size(), 2U);
		if (controls.size() == 2) {
			TS_ASSERT_EQUALS(controls[0].graphicPolygon.size(), 4U);
			TS_ASSERT(controls[0].contains(Common::Point(30, 30)));
			TS_ASSERT(controls[0].contains(Common::Point(60, 40))); // Diagonal edge
			TS_ASSERT(!controls[0].contains(Common::Point(65, 50)));
			TS_ASSERT(controls[1].contains(Common::Point(50, 40)));
			TS_ASSERT(!controls[1].contains(Common::Point(5, 5)));
		}
	}

	void testReadsSubstackBetweenControlSections() {
		byte data[96] = {};
		data[0] = 3; // Substack
		WRITE_BE_UINT32(data + 1, 200);
		WRITE_BE_UINT16(data + 21, 320);
		WRITE_BE_UINT16(data + 23, 200);
		data[37] = 4; // Card, after the stack fields
		WRITE_BE_UINT32(data + 38, 210);
		WRITE_BE_UINT16(data + 58, 320);
		WRITE_BE_UINT16(data + 60, 200);
		data[62] = 0; // No controls in this substack

		Common::MemoryReadStream stream(data, 63);
		Common::Array<Alida::StackData> substacks;
		TS_ASSERT(Alida::readSubstacks(stream, 0, substacks));
		TS_ASSERT_EQUALS(substacks.size(), 1U);
		if (substacks.size() == 1) {
			TS_ASSERT_EQUALS(substacks[0].header.object.id, 200U);
			TS_ASSERT_EQUALS(substacks[0].cards.size(), 1U);
			TS_ASSERT(substacks[0].controls.empty());
		}
	}

	void testReadsOverlayWithLongScript() {
		byte data[1024];
		makeProjector(data);
		Common::MemoryReadStream stream(data, sizeof(data));
		Alida::StackHeader result;

		TS_ASSERT(Alida::readProjector(stream, result));
		TS_ASSERT_EQUALS(result.offset, kStackStart);
		TS_ASSERT_EQUALS(result.object.id, 42U);
		TS_ASSERT_EQUALS(result.object.name, "X");
		TS_ASSERT_EQUALS(result.object.bounds.width(), 640);
		TS_ASSERT_EQUALS(result.object.bounds.height(), 420);
		TS_ASSERT_EQUALS(result.object.script, "test");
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
		TS_ASSERT_EQUALS(result.object.script, "test");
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
		result.object.id = 99;
		TS_ASSERT(!Alida::readProjector(truncated, result));
		TS_ASSERT_EQUALS(result.object.id, 99U);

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
