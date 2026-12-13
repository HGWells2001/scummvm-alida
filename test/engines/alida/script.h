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

#include "engines/alida/script.h"

class AlidaScriptTestSuite : public CxxTest::TestSuite {
public:
	void testIndexesCaseInsensitiveTerminatorsAndPreservesBody() {
		const Common::String script =
			"global count\r\n"
			"on Launch sender\r\n"
			"  if sender is empty then\r\n"
			"    put \"end Launch\" into sender\r\n"
			"  end if\r\n"
			"end launch\r\n"
			"private function NextStep x\n"
			"  return x + 1\n"
			"end NEXTSTEP\n";
		Common::Array<Alida::Handler> handlers;

		TS_ASSERT(Alida::indexHandlers(script, handlers));
		TS_ASSERT_EQUALS(handlers.size(), 2U);
		if (handlers.size() != 2)
			return;
		TS_ASSERT_EQUALS(handlers[0].name, "Launch");
		TS_ASSERT_EQUALS(handlers[0].declaration, script.find("on Launch"));
		TS_ASSERT_EQUALS(handlers[0].body, script.find("  if sender"));
		TS_ASSERT_EQUALS(handlers[0].end, script.find("end launch"));
		TS_ASSERT(handlers[1].kind == Alida::HandlerKind::Function);
	}

	void testSkipsComments() {
		const Common::String script =
			"/*\n"
			"on Absent\n"
			"*/\n"
			"-- on AlsoAbsent\n"
			"getProp Location\n"
			"  return \"here\"\n"
			"end Location\n";
		Common::Array<Alida::Handler> handlers;
		TS_ASSERT(Alida::indexHandlers(script, handlers));
		TS_ASSERT_EQUALS(handlers.size(), 1U);
		if (handlers.size() == 1) {
			TS_ASSERT_EQUALS(handlers[0].name, "Location");
			TS_ASSERT(handlers[0].kind == Alida::HandlerKind::GetProperty);
		}
	}

	void testRejectsIncompleteIndexWithoutChangingOutput() {
		Common::Array<Alida::Handler> handlers;
		TS_ASSERT(Alida::indexHandlers("on One\nend One\n", handlers));
		TS_ASSERT(!Alida::indexHandlers("on Two\non Three\nend Three\n", handlers));
		TS_ASSERT_EQUALS(handlers.size(), 1U);
		if (handlers.size() == 1)
			TS_ASSERT_EQUALS(handlers[0].name, "One");
	}
};
