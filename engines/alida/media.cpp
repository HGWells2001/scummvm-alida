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

#include "audio/audiostream.h"
#include "audio/decoders/aiff.h"
#include "audio/decoders/quicktime.h"
#include "common/debug.h"
#include "common/fs.h"
#include "common/ptr.h"
#include "common/stream.h"
#include "common/substream.h"
#include "common/textconsole.h"
#include "graphics/surface.h"
#include "image/jpeg.h"
#include "image/png.h"
#include "video/qt_decoder.h"

namespace Alida {

Audio::RewindableAudioStream *openSound(const Common::FSNode &file) {
	Common::ScopedPtr<Common::SeekableReadStream> stream(file.createReadStream());
	if (!stream || stream->size() < 12)
		return nullptr;

	const uint32 signature = stream->readUint32BE();
	if (stream->err() || !stream->seek(0))
		return nullptr;

	if (signature == MKTAG('F', 'O', 'R', 'M'))
		return Audio::makeAIFFStream(stream.release(), DisposeAfterUse::YES);

	return Audio::makeQuickTimeStream(stream.release(), DisposeAfterUse::YES);
}

bool openMovie(const Common::FSNode &file, Video::QuickTimeDecoder &decoder) {
	Common::SeekableReadStream *stream = file.createReadStream();
	return stream && decoder.loadStream(stream);
}

PlayerPlayback::PlayerPlayback(Audio::Mixer &mixer, ControlRecord &control)
	: _mixer(mixer), _control(control) {}

PlayerPlayback::~PlayerPlayback() {
	stop();
}

byte PlayerPlayback::mixerVolume() const {
	return MIN<uint>(_control.playLoudness, 100) * Audio::Mixer::kMaxChannelVolume / 100;
}

static bool skipSoundSamples(Audio::RewindableAudioStream &sound, uint32 ticks, bool looping) {
	const uint samplesPerFrame = sound.isStereo() ? 2 : 1;
	uint64 remaining = (uint64(ticks) * sound.getRate() / 600) * samplesPerFrame;
	uint64 consumed = 0;
	int16 samples[4096];
	while (remaining) {
		const int count = sound.readBuffer(samples, MIN<uint64>(remaining, ARRAYSIZE(samples)));
		if (count <= 0) {
			if (!looping || !consumed || !sound.rewind())
				return false;
			remaining %= consumed;
			consumed = 0;
		} else {
			consumed += count;
			remaining -= count;
		}
	}
	return true;
}

bool PlayerPlayback::start(const Common::FSNode &file, bool restoring) {
	stop();
	_movie.reset();
	_frame = nullptr;
	_frameCount = 0;
	_audioOffset = 0;

	if (_control.mediaPath.hasSuffixIgnoreCase(".mov")) {
		Common::ScopedPtr<Video::QuickTimeDecoder> movie(new Video::QuickTimeDecoder());
		if (!openMovie(file, *movie))
			return false;
		const Audio::Timestamp duration = movie->getDuration();
		const uint32 durationUnits = duration.totalNumberOfFrames();
		uint32 start = _control.currentTime;
		if (_control.playSelection && (!restoring || start < _control.startTime || start >= _control.endTime))
			start = _control.startTime;
		if (_control.playSelection && (_control.endTime <= start || _control.endTime > durationUnits))
			return false;
		if (start && start != durationUnits && !movie->seek(Audio::Timestamp(0, start, duration.framerate())))
			return false;
		if (_control.playSelection)
			movie->setEndTime(Audio::Timestamp(0, _control.endTime, duration.framerate()));
		movie->setVolume(mixerVolume());
		movie->start();
		_movie.reset(movie.release());
	} else {
		Audio::RewindableAudioStream *sound = openSound(file);
		if (!sound)
			return false;
		if (_control.currentTime && (!restoring || !skipSoundSamples(*sound, _control.currentTime, _control.looping))) {
			delete sound;
			return false;
		}
		_audioOffset = _control.currentTime;
		Audio::AudioStream *audio = sound;
		if (_control.looping)
			audio = new Audio::LoopingAudioStream(sound, 0, DisposeAfterUse::YES, false);
		const Audio::Mixer::SoundType type =
			_control.object.name.equalsIgnoreCase("music") ? Audio::Mixer::kMusicSoundType : Audio::Mixer::kSFXSoundType;
		_mixer.playStream(type, &_sound, audio, -1, mixerVolume());
		_audio = _mixer.isSoundHandleActive(_sound);
		if (!_audio)
			return false;
	}

	_control.playing = true;
	debug(1, "Alida: start player '%s' with '%s'", _control.object.name.c_str(), file.getName().c_str());
	return true;
}

void PlayerPlayback::stop() {
	if (_movie && _movie->isPlaying())
		_movie->stop();
	if (_audio) {
		_mixer.stopHandle(_sound);
		_audio = false;
	}
	_control.playing = false;
}

bool PlayerPlayback::skipMovie() {
	if (!_control.playing || !_movie || !_frame || _control.looping || _control.playSelection)
		return false;
	_control.currentTime = _movie->getDuration().totalNumberOfFrames();
	stop();
	debug(1, "Alida: skipped '%s' on left click after %u frames",
	      Common::Path(_control.mediaPath, '/').getLastComponent().toString('/').c_str(), _frameCount);
	return true;
}

bool PlayerPlayback::update() {
	if (!_control.playing)
		return false;

	if (_audio) {
		if (!_mixer.isSoundHandleActive(_sound))
			stop();
		return false;
	}
	if (!_movie)
		return false;
	if (_movie->endOfVideo()) {
		const Audio::Timestamp duration = _movie->getDuration();
		const uint32 loopStart = _control.playSelection ? _control.startTime : 0;
		if (!_control.looping || !_movie->seek(Audio::Timestamp(0, loopStart, duration.framerate()))) {
			debug(1, "Alida: player '%s' finished '%s' after %u frames", _control.object.name.c_str(),
			      Common::Path(_control.mediaPath, '/').getLastComponent().toString('/').c_str(), _frameCount);
			_control.currentTime = _control.playSelection ? _control.endTime : duration.totalNumberOfFrames();
			stop();
			return false;
		}
	}
	if (!_movie->needsUpdate())
		return false;

	const Graphics::Surface *nextFrame = _movie->decodeNextFrame();
	if (!nextFrame)
		return false;

	_frame = nextFrame;
	++_frameCount;
	return true;
}

uint32 PlayerPlayback::position() const {
	if (!_control.playing)
		return _control.currentTime;
	const uint32 millis = _movie ? _movie->getTime() : _mixer.getSoundElapsedTime(_sound);
	const uint unitsPerSecond = _movie ? _movie->getDuration().framerate() : 600;
	return uint64(millis) * unitsPerSecond / 1000 + _audioOffset;
}

void PlayerPlayback::updateVolume() {
	if (_audio)
		_mixer.setChannelVolume(_sound, mixerVolume());
	if (_movie)
		_movie->setVolume(mixerVolume());
}

namespace {

enum class SampleKind {
	Movie,
	Sound,
	JPEG,
	PNG
};

bool decodeImage(Common::SeekableReadStream &stream, SampleKind kind) {
	Image::JPEGDecoder jpeg;
	Image::PNGDecoder png;
	Image::ImageDecoder &decoder = kind == SampleKind::JPEG ?
		static_cast<Image::ImageDecoder &>(jpeg) : static_cast<Image::ImageDecoder &>(png);
	if (!decoder.loadStream(stream))
		return false;
	const Graphics::Surface *surface = decoder.getSurface();
	return surface && surface->w && surface->h;
}

bool decodeSample(const Common::FSNode &file, SampleKind kind) {
	switch (kind) {
	case SampleKind::Movie: {
		Video::QuickTimeDecoder decoder;
		if (!openMovie(file, decoder))
			return false;
		const Graphics::Surface *frame = decoder.decodeNextFrame();
		return frame && frame->w && frame->h;
	}
	case SampleKind::Sound: {
		Common::ScopedPtr<Audio::AudioStream> sound(openSound(file));
		int16 samples[256];
		return sound && sound->readBuffer(samples, ARRAYSIZE(samples)) > 0;
	}
	case SampleKind::JPEG:
	case SampleKind::PNG: {
		Common::ScopedPtr<Common::SeekableReadStream> fileStream(file.createReadStream());
		if (!fileStream)
			return false;
		return decodeImage(*fileStream, kind);
	}
	}
	return false;
}

class LibraryMovie : public Video::QuickTimeDecoder {
public:
	bool hasTrack(CodecType type) const {
		for (const Common::QuickTimeParser::Track *track : Common::QuickTimeParser::_tracks) {
			if (track->codecType == type)
				return true;
		}
		return false;
	}
};

bool verifyLibraryMovie(const Common::FSNode &file) {
	LibraryMovie movie;
	if (!openMovie(file, movie))
		return false;
	const bool hasPicture = movie.hasTrack(Common::QuickTimeParser::CODEC_TYPE_VIDEO);
	const bool hasSound = movie.hasTrack(Common::QuickTimeParser::CODEC_TYPE_AUDIO);
	if (hasPicture) {
		const Graphics::Surface *frame = movie.decodeNextFrame();
		if (!frame || !frame->w || !frame->h)
			return false;
	}
	if (hasSound && !decodeSample(file, SampleKind::Sound))
		return false;
	return hasPicture || hasSound;
}

struct LibraryScan {
	uint movies = 0;
	uint sounds = 0;
	uint images = 0;
	uint failures = 0;
};

void scanMediaDirectory(const Common::FSNode &directory, LibraryScan &scan) {
	Common::FSList entries;
	if (!directory.getChildren(entries, Common::FSNode::kListAll)) {
		++scan.failures;
		warning("Alida: cannot read media directory %s", directory.getName().c_str());
		return;
	}
	for (const Common::FSNode &entry : entries) {
		if (entry.isDirectory()) {
			// These are Macintosh resource-fork sidecars, rather than DVD data forks.
			if (!entry.getName().equalsIgnoreCase("RESOURCE.FRK"))
				scanMediaDirectory(entry, scan);
			continue;
		}
		const Common::String name = entry.getName();
		bool decoded;
		if (name.hasSuffixIgnoreCase(".mov")) {
			++scan.movies;
			decoded = verifyLibraryMovie(entry);
		} else if (name.hasSuffixIgnoreCase(".aif") || name.hasSuffixIgnoreCase(".aiff")) {
			++scan.sounds;
			decoded = decodeSample(entry, SampleKind::Sound);
		} else if (name.hasSuffixIgnoreCase(".jpg") || name.hasSuffixIgnoreCase(".png")) {
			++scan.images;
			decoded = decodeSample(entry, name.hasSuffixIgnoreCase(".jpg") ? SampleKind::JPEG : SampleKind::PNG);
		} else {
			continue;
		}
		if (!decoded) {
			++scan.failures;
			warning("Alida: could not decode library file %s", entry.getPath().toString('/').c_str());
		}
	}
}

} // namespace

bool verifyMediaLibrary(const Common::FSNode &root) {
	LibraryScan scan;
	scanMediaDirectory(root.getChild("Alida Game").getChild("M"), scan);
	scanMediaDirectory(root.getChild("Alida V"), scan);
	debugC(kDebugVerifyLibrary, "Alida: checked %u QuickTime files, %u AIFF files and %u images with %u failures",
	       scan.movies, scan.sounds, scan.images, scan.failures);
	return scan.failures == 0;
}

bool verifyMedia(const Common::FSNode &root) {
	static const struct {
		const char *path;
		SampleKind kind;
	} samples[] = {
		{"Alida Game/M/Alida Opening F.mov", SampleKind::Movie},
		{"Alida Game/M/Alida Opening S.mov", SampleKind::Movie},
		{"Alida V/activator@JA-)PL in.mov", SampleKind::Movie},
		{"Alida V/butteWalkEighth20 wani.mov", SampleKind::Movie},
		{"Alida Game/M/Alida Opening F.mov", SampleKind::Sound},
		{"Alida V/carriageLight.mov", SampleKind::Sound},
		{"Alida Game/M/aBayAmbience decresc.aif", SampleKind::Sound},
		{"Alida Game/M/aCogsAmbience decresc.aif", SampleKind::Sound},
		{"Alida V/SpecialFeatures/SoundBites/Ambience1.aif", SampleKind::Sound},
		{"Alida Game/M/aboutAlidaE.jpg", SampleKind::JPEG},
		{"Alida V/PlanetGraphics/A1.png", SampleKind::PNG}
	};
	bool passed = true;
	for (const auto &sample : samples) {
		const Common::FSNode file(root.getPath().append(Common::Path(sample.path, '/')));
		if (decodeSample(file, sample.kind)) {
			debugC(kDebugVerifyData, "Alida: decoded %s", sample.path);
		} else {
			warning("Alida: could not decode %s", sample.path);
			passed = false;
		}
	}
	return passed;
}

bool verifyEmbeddedImages(Common::SeekableReadStream &file, const Common::Array<ControlRecord> &controls) {
	uint decoded = 0;
	bool passed = true;
	for (const ControlRecord &control : controls) {
		if (control.kind != ControlKind::Image || !control.imageSize)
			continue;

		const uint32 compression = control.object.flags & (3u << 17 | 1u << 22);
		if (compression != (2u << 17) && compression != (3u << 17)) {
			warning("Alida: unsupported embedded image format for object %u", control.object.id);
			passed = false;
			continue;
		}

		Common::SeekableSubReadStream image(&file, control.imageOffset,
		                                   control.imageOffset + control.imageSize);
		if (decodeImage(image, compression == (2u << 17) ? SampleKind::JPEG : SampleKind::PNG)) {
			++decoded;
		} else {
			warning("Alida: could not decode embedded image for object %u", control.object.id);
			passed = false;
		}
	}
	debugC(kDebugVerifyData, "Alida: decoded %u embedded images", decoded);
	return passed;
}

} // namespace Alida
