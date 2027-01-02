/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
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
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#ifndef MU_PROJECT_IPROJECTFILESCONTROLLER_H
#define MU_PROJECT_IPROJECTFILESCONTROLLER_H

#include "modularity/imoduleinterface.h"
#include "types/ret.h"
#include "types/uri.h"
#include "io/path.h"

#include "types/projecttypes.h"

class QUrl;

namespace mu::project {
class IProjectFilesController : MODULE_CONTEXT_INTERFACE
{
    INTERFACE_ID(IProjectFilesController)

public:
    virtual ~IProjectFilesController() = default;

    virtual bool isUrlSupported(const QUrl& url) const = 0;
    virtual bool isFileSupported(const muse::io::path_t& path) const = 0;
    //! Whether the path is an audio file that can be opened as a new score.
    virtual bool isAudioFileSupported(const muse::io::path_t& path) const = 0;
    //! Open an audio file by first asking the user for the instruments and other
    //! settings of a new score, then attaching the audio to the created score.
    virtual bool openAudioFileAsNewScore(const muse::io::path_t& path) = 0;
    //! The audio waiting to be attached to the score the new score wizard creates.
    virtual bool hasPendingAudioForNewScore() const = 0;
    virtual muse::io::path_t takePendingAudioForNewScore() = 0;
    virtual muse::Ret openProject(const ProjectFile& file) = 0;
    virtual bool closeOpenedProject(bool goToHome = true) = 0;
    virtual bool saveProject(const muse::io::path_t& path = muse::io::path_t()) = 0;
    virtual bool saveProjectLocally(
        const muse::io::path_t& path = muse::io::path_t(), SaveMode saveMode = SaveMode::Save, bool createBackup = true) = 0;

    virtual const ProjectBeingDownloaded& projectBeingDownloaded() const = 0;
    virtual muse::async::Notification projectBeingDownloadedChanged() const = 0;

    virtual muse::Uri resolveNotationPageUri() const = 0;
};
}

#endif // MU_PROJECT_IPROJECTFILESCONTROLLER_H
