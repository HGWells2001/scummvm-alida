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

namespace Audio {
class AudioStream;
}
namespace Common {
class FSNode;
class SeekableReadStream;
}
namespace Video {
class QuickTimeDecoder;
}

namespace Alida {

enum {
	kDebugVerifyData = 1,
	kDebugVerifyStartup = 2
};

Audio::AudioStream *openSound(const Common::FSNode &file);
bool openMovie(const Common::FSNode &file, Video::QuickTimeDecoder &decoder);
bool verifyMedia(const Common::FSNode &root);
bool verifyEmbeddedImages(Common::SeekableReadStream &file, const Common::Array<ControlRecord> &controls);

} // namespace Alida

#endif
