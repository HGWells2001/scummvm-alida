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

Audio::AudioStream *openSound(const Common::FSNode &file) {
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

} // namespace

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
