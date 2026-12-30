/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 */

#pragma once

#include "global/io/path.h"
#include "project/iprojectaudiosettings.h"

namespace mu::project {
//! Reads the backing track (audio file + sync offset) embedded in a
//! Guitar Pro 7/8 .gp archive, if any.
class GpBackingTrackReader
{
public:
    struct Result {
        bool valid = false;
        AudioClipInfo clip;
        muse::ByteArray data;
    };

    //! score is the already imported score; its measures are used to turn the
    //! GP sync point (bar index + position in bar) into a score tick.
    static Result read(const muse::io::path_t& gpPath, const engraving::MasterScore* score);

    static bool isGuitarProSuffix(const std::string& suffix);
};
}
