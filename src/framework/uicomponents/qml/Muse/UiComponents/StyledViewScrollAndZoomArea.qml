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
import QtQuick

import "internal"

PinchArea {
    id: root

    //! NOTE Without a drag axis PinchArea only becomes active once the fingers
    //! change distance or rotate. Two fingers moving together (parallel pan)
    //! never starts the pinch gesture, so allow dragging to receive updates.
    pinch.dragAxis: Pinch.XAndYAxis

    required default property Item view

    property alias horizontalScrollbarSize: horizontalScrollBar.size
    property alias startHorizontalScrollPosition: horizontalScrollBar.position

    property alias verticalScrollbarSize: verticalScrollBar.size
    property alias startVerticalScrollPosition: verticalScrollBar.position

    signal pinchToZoom(real scale, var pos)
    signal panBy(real dx, real dy)
    signal scrollHorizontal(real newPos)
    signal scrollVertical(real newPos)

    property point lastPinchCenter: Qt.point(0, 0)
    property real lastPinchDistance: 0
    property real pinchSpreadTravel: 0
    property real pinchPanTravel: 0
    // Locked once per gesture: "zoom" suppresses pan, "pan" suppresses zoom.
    property string pinchMode: ""

    function pinchDistance(pinch) {
        const dx = pinch.point2.x - pinch.point1.x
        const dy = pinch.point2.y - pinch.point1.y
        return Math.sqrt(dx * dx + dy * dy)
    }

    onPinchStarted: function(pinch) {
        lastPinchCenter = Qt.point(pinch.center.x, pinch.center.y)
        lastPinchDistance = pinch.pointCount >= 2 ? pinchDistance(pinch) : 0
        pinchSpreadTravel = 0
        pinchPanTravel = 0
        pinchMode = ""
    }

    onPinchUpdated: function(pinch) {
        const hasTwoFingers = pinch.pointCount >= 2
        const dx = pinch.center.x - lastPinchCenter.x
        const dy = pinch.center.y - lastPinchCenter.y
        lastPinchCenter = Qt.point(pinch.center.x, pinch.center.y)

        if (hasTwoFingers) {
            const dist = pinchDistance(pinch)
            if (lastPinchDistance > 0) {
                pinchSpreadTravel += Math.abs(dist - lastPinchDistance)
            }
            lastPinchDistance = dist
            if (pinchMode === "") {
                pinchPanTravel += Math.sqrt(dx * dx + dy * dy)
            }
        }

        if (pinchMode === "" && hasTwoFingers) {
            if (pinchSpreadTravel > pinchPanTravel * 1.5 && pinchSpreadTravel > 6) {
                pinchMode = "zoom"
            } else if (pinchPanTravel > pinchSpreadTravel * 1.5 && pinchPanTravel > 6) {
                pinchMode = "pan"
            } else if (pinchSpreadTravel > 24) {
                pinchMode = "zoom"
            } else if (pinchPanTravel > 24) {
                pinchMode = "pan"
            }
        }

        if (pinchMode === "zoom") {
            if (pinch.previousScale > 0 && Math.abs(pinch.scale - pinch.previousScale) > 0.0001) {
                root.pinchToZoom(pinch.scale / pinch.previousScale, pinch.center)
            }
        } else if (pinchMode === "pan") {
            // Two fingers moving together (without changing their distance) pan the
            // view, just like dragging a map. Single-finger input keeps working.
            if (hasTwoFingers && (Math.abs(dx) > 0.01 || Math.abs(dy) > 0.01)) {
                root.panBy(dx, dy)
            }
        }
    }

    onPinchFinished: {
        lastPinchCenter = Qt.point(0, 0)
        lastPinchDistance = 0
        pinchMode = ""
    }

    // A macOS feature which allows double-tapping with two fingers to zoom in or out
    onSmartZoom: function(pinch) {
        root.pinchToZoom(pinch.scale === 0 ? 0.5 : 2, pinch.center)
    }

    children: [ view, horizontalScrollBar, verticalScrollBar ]

    ViewScrollBar {
        id: horizontalScrollBar
        orientation: Qt.Horizontal

        onMoved: function(newPosition) {
            root.scrollHorizontal(newPosition)
        }
    }

    ViewScrollBar {
        id: verticalScrollBar
        orientation: Qt.Vertical

        onMoved: function(newPosition) {
            root.scrollVertical(newPosition)
        }
    }
}
