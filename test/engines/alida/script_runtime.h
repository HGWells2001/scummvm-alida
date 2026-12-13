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

#include "engines/alida/script_runtime.h"

class AlidaScriptRuntimeTestSuite : public CxxTest::TestSuite {
	class Host : public Alida::ScriptHost {
	public:
		Common::String property;
		Common::String setting;
		uint calls = 0;

		Common::String menu = "First\nSecond\nThird";
		bool fileOpen = false;
		bool writeRequested = false;

		bool pathExists(const Common::String &path, bool directory, bool &exists) override {
			exists = !directory && path == "/dvd/language.txt";
			return true;
		}

		bool openFile(const Common::String &path, bool open, bool write) override {
			writeRequested = writeRequested || write;
			if (path != "/dvd/language.txt" || fileOpen == open)
				return false;
			fileOpen = open;
			return true;
		}

		bool readFile(const Common::String &path, uint length, Common::String &value) override {
			if (!fileOpen || path != "/dvd/language.txt" || length != 1)
				return false;
			value = "I";
			return true;
		}

		Common::String written;

		bool askFile(const Common::String &prompt, Common::String &path) override {
			if (prompt != "Choose a slot")
				return false;
			path = "slot.ali";
			return true;
		}

		bool readFileLines(const Common::String &path, uint count, Common::String &value) override {
			if (path != "slot.ali" || count != 1)
				return false;
			value = written;
			return true;
		}

		bool writeFile(const Common::String &path, const Common::String &value) override {
			if (path != "slot.ali")
				return false;
			written += value;
			return true;
		}

		Alida::ScriptRuntime *runtime = nullptr;

		bool callFunction(uint script, const Common::String &name, const Common::Array<Common::String> &arguments,
		                  Common::String &value) override {
			if (!name.equalsIgnoreCase("testBytes") || !arguments.empty())
				return false;
			const char data[] = {'\xdc', '\x05', '\x00', '\x00'};
			value = Common::String(data, sizeof(data));
			return true;
		}

		Common::Array<uint> waits;
		Common::String sentTarget;
		Common::String sentMessage;
		uint sentDelay = 0;

		bool waitTicks(uint ticks) override {
			waits.push_back(ticks);
			return true;
		}

		bool sendMessage(uint script, const Common::String &target, const Common::String &message,
		                 uint ticks) override {
			sentTarget = target;
			sentMessage = message;
			sentDelay = ticks;
			return true;
		}

		bool getProperty(uint script, const Common::String &reference, Common::String &value) override {
			if (reference.equalsIgnoreCase("text of button ID 7")) {
				value = menu;
				return true;
			}
			if (!reference.equalsIgnoreCase("screenLoc"))
				return false;
			value = "320,220";
			return true;
		}

		bool setProperty(uint script, const Common::String &reference, const Common::String &value) override {
			if (reference.equalsIgnoreCase("text of button ID 7"))
				menu = value;
			property = reference;
			setting = value;
			return true;
		}

		bool runCommand(uint script, const Common::String &name, const Common::Array<Common::String> &arguments) override {
			if (runtime && name.equalsIgnoreCase("go")) {
				if (arguments.size() != 1 || arguments[0] != "card \"Scene\"")
					return false;
				uint id;
				Alida::ScriptError error;
				if (!runtime->addScript("on openCard\nglobal opened\nput \"yes\" into opened\nend openCard\n", &id))
					return false;
				return runtime->send({id, 0}, "openCard", {}, error) == Alida::MessageResult::Handled;
			}
			if (!name.equalsIgnoreCase("refresh"))
				return false;
			++calls;
			return true;
		}
	};

public:
	void testRunsScopedGlobalsAndNamedArguments() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch initial\n"
			"global score\n"
			"put initial + 2 * 3 into score\n"
			"advance score\n"
			"end Launch\n"
			"on advance increment\n"
			"global SCORE\n"
			"put SCORE + increment into SCORE\n"
			"end advance\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "launch", {"4"}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("Score"), "20");
	}

	void testFollowsMessagePathOnPass() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript("on mouseUp\npass mouseUp\nend mouseUp\n"));
		TS_ASSERT(runtime.addScript("on mouseUp\nrefresh\nend mouseUp\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0, 1}, "MOUSEUP", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.calls, 1U);
		TS_ASSERT(runtime.send({0, 1}, "unknown", {}, error) == Alida::MessageResult::Unhandled);
	}

	void testInlineIfWithElseStatementOnNextLine() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe selected\n"
			"global result\n"
			"if selected is true then put \"first\" into result\n"
			"else put \"second\" into result\n"
			"put \" done\" after result\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {"true"}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "first done");
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {"false"}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "second done");
	}

	void testWritesIndexedItemsAndPadsMissingItems() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global result\n"
			"put \"first\" into result\n"
			"put 3 into selected\n"
			"put \"third\" into item selected of result\n"
			"put \"second\" into item 2 of result\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "first,second,third");
	}

	void testItemZeroProducesAnEmptyChunk() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global result\n"
			"put 0 into index\n"
			"put item index of \"100,200\" into result\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT(runtime.global("result").empty());
	}

	void testSaveScriptFileSyntax() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global result, delimiter\n"
			"ask file \"Choose a slot\"\n"
			"put it into destination\n"
			"put the itemDelimiter into delimiter\n"
			"write \"example\" to file destination\n"
			"write return to file destination\n"
			"read from file destination for 1 line\n"
			"delete last char of it\n"
			"put it into result\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.written, "example\n");
		TS_ASSERT_EQUALS(runtime.global("result"), "example");
		TS_ASSERT_EQUALS(runtime.global("delimiter"), ",");
	}

	void testFileWriteModeUsesTheHostRatherThanAPathExpression() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"open file \"/dvd/language.txt\" for write\n"
			"close file \"/dvd/language.txt\"\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT(host.writeRequested);
		TS_ASSERT(!host.fileOpen);
	}

	void testIfBranchesAndShortCircuit() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\r\n"
			"if false and the nonexistent then\r\n"
			"unknown\r\n"
			"else if 2 is not 3 then\r\n"
			"if false then unknown else refresh\r\n"
			"else\r\n"
			"unknown\r\n"
			"end if\r\n"
			"end Launch\r\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.calls, 1U);
	}

	void testContinuedPropertyAssignmentAndComments() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"get the screenLoc\n"
			"set the loc of this stack to \\\n"
			"it & \"# --\" -- outside quotes\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.property, "loc of this stack");
		TS_ASSERT_EQUALS(host.setting, "320,220# --");
	}

	void testSelectsLanguageFromReadonlyFileAndGroupedCases() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"global locale\n"
			"set the itemDelimiter to \"/\"\n"
			"put \"/dvd/Game.exe\" into path\n"
			"put \"language.txt\" into the last item of path\n"
			"if there is a file path then\n"
			"open file path\n"
			"read from file path for 1 char\n"
			"close file path\n"
			"switch it\n"
			"case \"S\"\n"
			"case \"I\"\n"
			"put it into locale\n"
			"break\n"
			"default\n"
			"put \"E\" into locale\n"
			"end switch\n"
			"end if\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("locale"), "I");
		TS_ASSERT(!host.fileOpen);
	}

	void testModifiesNestedMenuTextChunks() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"put \"(Replacement\" into line 2 of button ID 7\n"
			"put \"!c\" before line 3 of button ID 7\n"
			"if char 1 to 2 of line 3 of button ID 7 is \"!c\" then\n"
			"delete char 1 to 2 of line 3 of button ID 7\n"
			"end if\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.menu, "First\n(Replacement\nThird");
	}

	void testCallsFunctionsAndDecodesBinaryWithoutLosingNulBytes() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"constant formatCode = \"H2H2H2H2\"\n"
			"global frequency\n"
			"local a,b,c,d\n"
			"get binaryDecode(formatCode,testBytes(),a,b,c,d)\n"
			"if it is 4 then put toDecimal(d & c & b & a) into frequency\n"
			"end Launch\n"
			"function toDecimal octets\n"
			"return baseConvert(octets,16,10)\n"
			"end toDecimal\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("frequency"), "1500");
	}

	void testNavigationCanRegisterAndSendCardHandlerWhileCallerRuns() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		host.runtime = &runtime;
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"go card \"Scene\"\n"
			"global completion\n"
			"put \"done\" into completion\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("completion"), "done");
		TS_ASSERT_EQUALS(runtime.global("opened"), "yes");
	}

	void testRepeatReevaluatesWhileAndUntilConditions() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global counter\n"
			"put 0 into counter\n"
			"repeat while counter < 2\n"
			"  put counter + 1 into counter\n"
			"end repeat\n"
			"repeat until counter = 5\n"
			"  put counter + 1 into counter\n"
			"end repeat\n"
			"repeat while counter < 5\n"
			"  put 99 into counter\n"
			"end repeat\n"
			"repeat until counter = 5\n"
			"  put 99 into counter\n"
			"end repeat\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("counter"), "5");
	}

	void testRepeatWithStepAndNestedExit() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"global count\n"
			"put 0 into count\n"
			"repeat with n = 0 to 10 step 2\n"
			"if n = 8 then exit repeat\n"
			"put count + n into count\n"
			"wait 2\n"
			"end repeat\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("count"), "12");
		TS_ASSERT_EQUALS(host.waits.size(), 4U);
	}

	void testSendUsesTargetAndEvaluatedDelay() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"send Resume to stack \"Setup Screen\" in 30 + 30\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(host.sentTarget, "stack \"Setup Screen\"");
		TS_ASSERT_EQUALS(host.sentMessage, "Resume");
		TS_ASSERT_EQUALS(host.sentDelay, 60U);
	}

	void testDeletesFinalPathItemAndReadsIndexedItem() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on Launch\n"
			"global path,element\n"
			"put item 2 of \"alpha,beta,gamma\" into element\n"
			"set the itemDelimiter to \"/\"\n"
			"put \"D:/game/engine.exe\" into path\n"
			"delete the last item of path\n"
			"end Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("element"), "beta");
		TS_ASSERT_EQUALS(runtime.global("path"), "D:/game");
	}

	void testRepeatsDownToWithAnExplicitOrDefaultStep() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		const char script[] =
			"on startup\n"
			"global result\n"
			"put empty into result\n"
			"repeat with n = 8 down to 0 step 2\n"
			"put n after result\n"
			"end repeat\n"
			"repeat with n = 3 down to 1\n"
			"put n after result\n"
			"end repeat\n"
			"end startup\n";
		TS_ASSERT(runtime.addScript(script));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "startup", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "86420321");
	}

	void testAcceptsTrailingSeparatorInTheGlobalList() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global firstValue,secondValue,\n"
			"put 4 into firstValue\n"
			"put 7 into secondValue\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("firstValue"), "4");
		TS_ASSERT_EQUALS(runtime.global("secondValue"), "7");
	}

	void testRunsAnInlineElseInAMultilineBranch() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global result\n"
			"if false then\n"
			"  put 1 into result\n"
			"else put 2 into result\n"
			"end if\n"
			"if true then\n"
			"  put 3 after result\n"
			"else put 4 after result\n"
			"put 5 after result\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "235");
	}

	void testExplicitExitSwitchContinuesTheOuterRepeat() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global result\n"
			"put empty into result\n"
			"repeat with n = 1 to 3\n"
			"switch\n"
			"case true\n"
			"if n = 2 then exit switch\n"
			"put n after result\n"
			"break\n"
			"default\n"
			"unknown\n"
			"end switch\n"
			"put \".\" after result\n"
			"end repeat\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("result"), "1..3.");
	}

	void testRepeatsAnEvaluatedNumberOfTimes() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript(
			"on probe\n"
			"global count\n"
			"put 0 into count\n"
			"repeat for (1 + 2) times\n"
			"  put count + 1 into count\n"
			"end repeat\n"
			"repeat 0 times\n"
			"  put 99 into count\n"
			"end repeat\n"
			"end probe\n"));
		Alida::ScriptError error;
		TS_ASSERT_EQUALS(runtime.send({0}, "probe", {}, error), Alida::MessageResult::Handled);
		TS_ASSERT_EQUALS(runtime.global("count"), "3");
	}

	void testReportsUnsupportedCommandAndSourceLine() {
		Host host;
		Alida::ScriptRuntime runtime(host);
		TS_ASSERT(runtime.addScript("on Launch\nrefresh\nmissing\nrefresh\nend Launch\n"));
		Alida::ScriptError error;
		TS_ASSERT(runtime.send({0}, "Launch", {}, error) == Alida::MessageResult::Failed);
		TS_ASSERT_EQUALS(error.handler, "Launch");
		TS_ASSERT_EQUALS(error.line, 3U);
		TS_ASSERT_EQUALS(error.message, "Unsupported command missing");
		TS_ASSERT_EQUALS(host.calls, 1U);
	}
};
