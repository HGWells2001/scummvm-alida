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

#include "alida/media.h"
#include "base/plugins.h"
#include "engines/advancedDetector.h"

namespace Alida {

static const PlainGameDescriptor games[] = {
	{"alida", "Alida"},
	{nullptr, nullptr}
};

static const ADGameDescription descriptions[] = {
	{
		"alida",
		"DVD",
		{
			{"Alida Game/Alida.exe", 0, "49e340482468ec55335f2f1a90502c58", 6267164},
			{"Alida Game/M/Alida Opening F.mov", 0, "1fa4617471e68c66e205c9cfa8401c32", 13703377},
			{"Alida V/activator at FC in.mov", 0, "4526677968f31a1947b2aa731803837c", 197357},
			AD_LISTEND
		},
		Common::UNK_LANG,
		Common::kPlatformWindows,
		ADGF_UNSTABLE,
		GUIO1(GUIO_NOMIDI)
	},
	AD_TABLE_END_MARKER
};

static const DebugChannelDef debugChannels[] = {
	{kDebugVerifyData, "verifydata", "Validate the projector and decode samples from the DVD"},
	{kDebugVerifyStartup, "verifystartup", "Check execution of MetaCard startup and language selection"},
	{kDebugVerifyIntro, "verifyintro", "Check the DVD route with all cinematics"},
	{kDebugVerifyRoute, "verifyroute", "Check the DVD route with the original Alt-key skips"},
	{kDebugVerifySave, "verifysave", "Check the original save scripts with a wharf round trip"},
	{kDebugVerifyLoad, "verifyload", "Check loading an Alida save selected in the launcher"},
	{kDebugVerifyMoon, "verifymoon", "Check the Moon tone puzzle and its original transport"},
	{kDebugVerifyConal, "verifyconal", "Check the Conal thumb controls and the code for Arin's vault"},
	{kDebugVerifyTurret, "verifyturret", "Check the original turret marbles and the sphere gate"},
	{kDebugVerifyPrisonEnding, "verifyprisonending", "Check the Study prison device and the alternate ending"},
	{kDebugVerifyExactSave, "verifyexactsave", "Check exact view, active media and timed messages across saving"},
	{kDebugVerifyBud, "verifybud", "Check the eight controls for raising the original Bud mechanism"},
	{kDebugVerifyMenus, "verifymenus", "Check the original menus and ScummVM slot dialogs"},
	{kDebugVerifyVaultFinales, "verifyvaultfinales", "Check the two endings that start with the central vault unlocked"},
	{kDebugVerifyAlphabeter, "verifyalphabeter", "Check the original timed Alphabeter clue decoder"},
	{kDebugVerifyLibrary, "verifylibrary", "Open and decode every external DVD movie, AIFF and still image"},
	{kDebugVerifyMovieSkip, "verifymovieskip", "Check that a left click skips an opening movie during playback"},
	DEBUG_CHANNEL_END
};

class AlidaMetaEngineDetection : public AdvancedMetaEngineDetection<ADGameDescription> {
public:
	AlidaMetaEngineDetection() : AdvancedMetaEngineDetection(descriptions, games) {
		_flags = kADFlagMatchFullPaths;
		_maxScanDepth = 3;
	}

	const DebugChannelDef *getDebugChannels() const override { return debugChannels; }

	const char *getName() const override { return "alida"; }
	const char *getEngineName() const override { return "Alida"; }
	const char *getOriginalCopyright() const override { return "Alida (C) Dejavu Worlds"; }
};

} // namespace Alida

REGISTER_PLUGIN_STATIC(ALIDA_DETECTION, PLUGIN_TYPE_ENGINE_DETECTION, Alida::AlidaMetaEngineDetection);
