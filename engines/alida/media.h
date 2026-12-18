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

#ifndef ALIDA_MEDIA_H
#define ALIDA_MEDIA_H

#include "alida/projector.h"
#include "audio/mixer.h"
#include "common/ptr.h"

namespace Audio {
class RewindableAudioStream;
}
namespace Common {
class FSNode;
class SeekableReadStream;
}
namespace Graphics {
struct Surface;
}
namespace Video {
class QuickTimeDecoder;
}

namespace Alida {

enum {
	kDebugVerifyData = 1,
	kDebugVerifyStartup = 2,
	kDebugVerifyIntro = 3,
	kDebugVerifyRoute = 4,
	kDebugVerifySave = 5,
	kDebugVerifyLoad = 6,
	kDebugVerifyMoon = 7,
	kDebugVerifyConal = 8,
	kDebugVerifyTurret = 9,
	kDebugVerifyPrisonEnding = 10,
	kDebugVerifyExactSave = 11,
	kDebugVerifyBud = 12,
	kDebugVerifyMenus = 13,
	kDebugVerifyVaultFinales = 14,
	kDebugVerifyAlphabeter = 15,
	kDebugVerifyLibrary = 16,
	kDebugVerifyMovieSkip = 17
};

Audio::RewindableAudioStream *openSound(const Common::FSNode &file);
bool openMovie(const Common::FSNode &file, Video::QuickTimeDecoder &decoder);
bool verifyMedia(const Common::FSNode &root);
bool verifyMediaLibrary(const Common::FSNode &root);
bool verifyEmbeddedImages(Common::SeekableReadStream &file, const Common::Array<ControlRecord> &controls);

class PlayerPlayback {
public:
	PlayerPlayback(Audio::Mixer &mixer, ControlRecord &control);
	~PlayerPlayback();

	bool start(const Common::FSNode &file, bool restoring = false);
	void stop();
	bool skipMovie();
	bool update();
	void updateVolume();
	uint32 position() const;
	const Graphics::Surface *frame() const { return _frame; }
	void discardFrame() { _frame = nullptr; }
	const ControlRecord &control() const { return _control; }

private:
	byte mixerVolume() const;

	Audio::Mixer &_mixer;
	ControlRecord &_control;
	Common::ScopedPtr<Video::QuickTimeDecoder> _movie;
	Audio::SoundHandle _sound;
	const Graphics::Surface *_frame = nullptr;
	uint _frameCount = 0;
	uint32 _audioOffset = 0;
	bool _audio = false;
};

} // namespace Alida

#endif
