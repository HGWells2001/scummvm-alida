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

#ifndef ALIDA_SCRIPT_H
#define ALIDA_SCRIPT_H

#include "common/array.h"
#include "common/str.h"

namespace Alida {

enum class HandlerKind {
	Message,
	Function,
	GetProperty,
	SetProperty
};

struct Handler {
	HandlerKind kind = HandlerKind::Message;
	Common::String name;
	uint declaration = 0;
	uint body = 0;
	uint end = 0;
};

// Offsets refer to the original script bytes. The index does not execute
// statements or rewrite the script.
bool indexHandlers(const Common::String &script, Common::Array<Handler> &handlers);

} // namespace Alida

#endif
