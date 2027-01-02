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
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

namespace muse::ui {
//! On Android Qt does not always bring up the system keyboard for a text field
//! that was focused by a touch tap. Install a lightweight controller that asks
//! for it only when the focus came from a finger touch on a text input and no
//! hardware keyboard is attached; mouse, stylus and hardware-keyboard focus
//! leave the system keyboard alone.
void installAndroidSoftKeyboardSupport();
}
