/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <cstddef>

#include "global/types/bytearray.h"

namespace muse::audio::encode {
//! Keeps the accompaniment packed into a score small enough to move around
//! without throwing away quality: files already within the limit are kept
//! untouched, oversized ones are re-encoded to AAC (ADTS) with the highest bitrate
//! that still fits the limit for their length.
class AudioClipCompressor
{
public:
    static constexpr size_t DEFAULT_LIMIT_BYTES = 3 * 1024 * 1024; //!< 3 MiB

    //! Returns true when `output` is a newly encoded AAC (ADTS), false when the input
    //! was kept as is (too small, already compressed, or could not be decoded).
    static bool compressToLimit(const muse::ByteArray& input, muse::ByteArray& output,
                                size_t limitBytes = DEFAULT_LIMIT_BYTES);
};
}
