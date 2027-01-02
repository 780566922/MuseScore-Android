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

//! NOTE: Android "hard port" shell, mirroring the desktop layout:
//! a full menu bar row at the top (same AppMenuBar as Windows/Linux desktop),
//! with the dock window content below. Keyboard & mouse are the primary input,
//! like WPS PC edition on Android tablets.

import QtQuick

import Muse.Ui
import Muse.UiComponents

import MuseScore.AppShell

AppWindow {
    id: root

    Component.onCompleted: {
        window.init()
    }

    // The desktop-derived dock layout needs about 1100x720dp. Tablets in
    // portrait, phones, split-screen windows and foldable posture changes can
    // all give a smaller or changing logical window, so lay the UI out on a
    // design canvas that always fits inside the safe area and scale it to the
    // window. androidUiScale is the base Qt scale Java applied to phones; work
    // in OS density-independent pixels so the same formula also recovers when
    // a foldable unfolds (the Qt base scale cannot be changed after startup).
    readonly property real uiDesignMinWidth: 1100
    readonly property real uiDesignMinHeight: 720
    // Qt 6.10 already lays the window's contentItem out inside the Android
    // display-cutout / system-bar safe area, so do not add the bridge insets
    // again here (that used to double the left cutout gap on punch-hole phones).
    readonly property real safeWidth: Math.max(0, safeRoot.width)
    readonly property real safeHeight: Math.max(0, safeRoot.height)
    readonly property real osSafeWidth: safeWidth * androidUiScale
    readonly property real osSafeHeight: safeHeight * androidUiScale
    readonly property real uiScale: {
        if (Qt.platform.os !== "android") {
            return 1
        }
        if (root.width <= 0 || root.height <= 0 || androidUiScale <= 0) {
            return 1
        }
        return Math.max(0.1, Math.min(1, osSafeWidth / uiDesignMinWidth, osSafeHeight / uiDesignMinHeight)
                        / androidUiScale)
    }

    Item {
        id: safeRoot

        anchors.fill: parent

        Item {
            id: uiRoot

            width: Math.max(0, safeRoot.width / root.uiScale)
            height: Math.max(0, safeRoot.height / root.uiScale)

            transform: Scale {
                origin.x: 0
                origin.y: 0
                xScale: root.uiScale
                yScale: root.uiScale
            }

            //! NOTE: Same in-window menu bar as Windows/Linux desktop. There is no
            //! native global menu on Android, so the QML menu bar is always used.
            //! On narrow screens (phone portrait) the full menu is wider than the
            //! window, so allow horizontal scrolling to keep every menu reachable.
            Flickable {
                id: menuFlickable

                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: Math.max(0, appMenuBar.height)

                contentWidth: appMenuBar.width
                contentHeight: appMenuBar.height
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                AppMenuBar {
                    id: appMenuBar

                    appWindow: root
                }
            }

            WindowContent {
                id: window

                x: 0
                y: menuFlickable.height
                width: parent.width
                height: Math.max(0, parent.height - menuFlickable.height)
            }
        }
    }
}
