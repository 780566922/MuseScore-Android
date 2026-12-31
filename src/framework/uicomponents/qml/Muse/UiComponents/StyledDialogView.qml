/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-CLA-applies
 *
 * MuseScore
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

import Muse.Ui
import Muse.UiComponents

DialogView {
    id: root

    default property alias contentData: contentBody.data

    property alias background: contentBackground

    property alias width: rootContainer.width
    property alias height: rootContainer.height

    property int margins: 0

    property alias navigationSection: navSec

    property bool closeOnEscape : true

    contentWidth: 240
    contentHeight: contentBody.childrenRect.height

    onOpened: {
        navSec.requestActive()
        root.navigationActivateRequested()
        accessibilityActiveTimer.start()
    }

    signal navigationActivateRequested()
    signal accessibilityActivateRequested()

    property Timer accessibilityActiveTimer: Timer {
        interval: 500
        repeat: false

        onTriggered: {
            root.accessibilityActivateRequested()
        }
    }

    contentItem: FocusScope {
        id: rootContainer
        width: contentBody.width + (root.margins + root.frameMargin) * 2
        height: contentBody.height + (root.margins + root.frameMargin) * 2 + titleBar.height

        implicitWidth: contentBody.implicitWidth + (root.margins + root.frameMargin) * 2
        implicitHeight: contentBody.implicitHeight + (root.margins + root.frameMargin) * 2 + titleBar.height

        //! NOTE: must to be inside QQuickItem to define a window by parent
        NavigationSection {
            id: navSec
            name: root.objectName !== "" ? root.objectName : "StyledDialogView"
            type: NavigationSection.Exclusive
            enabled: root.isOpened
            order: 1

            onActiveChanged: {
                if (navSec.active) {
                    rootContainer.forceActiveFocus()
                }
            }

            onNavigationEvent: function(event) {
                if (event.type === NavigationEvent.Escape && root.closeOnEscape) {
                    root.close()
                }
            }
        }

        StyledRectangularShadow {
            anchors.fill: contentBackground
            visible: root.frameless || root.frameMargin > 0
            radius: contentBackground.radius
        }

        Rectangle {
            id: contentBackground
            anchors.fill: parent
            anchors.margins: root.frameMargin
            color: ui.theme.backgroundPrimaryColor
            radius: root.frameless ? 4 : (root.frameMargin > 0 ? 8 : 0)
            border.width: (root.frameless || root.frameMargin > 0) ? 1 : 0
            border.color: ui.theme.strokeColor
        }

        //! NOTE Android has no system window decorations. Draw the same
        // title bar that desktop window managers provide: title, close button,
        // and drag-to-move. On desktop titleBarHeight is 0 and this is hidden.
        Rectangle {
            id: titleBar

            x: root.frameMargin
            y: root.frameMargin
            width: parent.width - root.frameMargin * 2
            height: root.titleBarHeight
            visible: height > 0
            color: "transparent"
            z: 1

            MouseArea {
                id: titleDragArea

                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                preventStealing: true

                onPressed: function(mouse) {
                    var p = titleDragArea.mapToItem(null, mouse.x, mouse.y)
                    root.beginWindowDrag(Qt.point(p.x, p.y))
                }

                onReleased: {
                    root.endWindowDrag()
                }

                onCanceled: {
                    root.endWindowDrag()
                }
            }

            Text {
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.right: closeButton.left
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter

                text: root.title
                color: ui.theme.fontPrimaryColor
                font: ui.theme.bodyFont
                elide: Text.ElideRight
                wrapMode: Text.NoWrap
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: ui.theme.strokeColor
            }

            FlatButton {
                id: closeButton

                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter

                icon: IconCode.CLOSE_X_ROUNDED
                transparent: true
                drawFocusBorderInsideRect: true

                navigation.name: "DialogCloseButton"
                navigation.accessible.name: qsTrc("global", "Close")

                onClicked: {
                    root.close()
                }
            }
        }

        Item {
            id: contentBody
            anchors.fill: parent
            anchors.margins: root.margins + root.frameMargin
            anchors.topMargin: root.margins + root.frameMargin + titleBar.height

            implicitWidth: root.contentWidth
            implicitHeight: root.contentHeight
        }
    }
}
