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
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents

RowLayout {
    id: root

    property alias currentZoomPercentage: zoomInputField.value
    property alias minZoomPercentage: zoomInputField.minValue
    property alias maxZoomPercentage: zoomInputField.maxValue
    property var availableZoomList: []

    readonly property bool touchFriendly: Qt.platform.os === "android"

    property NavigationPanel navigationPanel: null
    property int navigationOrderMin: 0
    readonly property int navigationOrderMax: root.touchFriendly
                                                  ? zoomMenuButton.navigation.order
                                                  : menuButton.navigation.order

    signal changeZoomPercentageRequested(var newZoomPercentage)
    signal changeZoomRequested(var zoomId)
    signal zoomInRequested()
    signal zoomOutRequested()

    spacing: 0

    FlatButton {
        id: zoomOutButton
        icon: IconCode.ZOOM_OUT
        iconFont: ui.theme.toolbarIconsFont

        Layout.preferredWidth: root.touchFriendly ? 32 : height
        Layout.preferredHeight: 28
        width: height
        height: 28
        transparent: true

        navigation.panel: root.navigationPanel
        navigation.order: root.navigationOrderMin
        accessible.name: qsTrc("notation", "Zoom out")

        onClicked: {
            root.zoomOutRequested()
        }
    }

    FlatButton {
        id: zoomInButton
        Layout.leftMargin: root.touchFriendly ? 0 : 4

        icon: IconCode.ZOOM_IN
        iconFont: ui.theme.toolbarIconsFont

        Layout.preferredWidth: root.touchFriendly ? 32 : height
        Layout.preferredHeight: 28
        width: height
        height: 28
        transparent: true

        navigation.panel: root.navigationPanel
        navigation.order: zoomOutButton.navigation.order + 1
        accessible.name: qsTrc("notation", "Zoom in")

        onClicked: {
            root.zoomInRequested()
        }
    }

    MenuButton {
        id: zoomMenuButton
        visible: root.touchFriendly
        Layout.leftMargin: 2
        Layout.preferredHeight: 28
        Layout.preferredWidth: Math.max(78, implicitWidth)

        transparent: true

        contentItem: Item {
            implicitWidth: zoomLabelRow.implicitWidth + 8
            implicitHeight: 28

            RowLayout {
                id: zoomLabelRow
                anchors.centerIn: parent
                spacing: 1

                StyledTextLabel {
                    text: root.currentZoomPercentage + "%"
                    font: ui.theme.bodyFont
                    color: ui.theme.fontPrimaryColor
                }

                StyledIconLabel {
                    iconCode: IconCode.SMALL_ARROW_DOWN
                    font: ui.theme.iconsFont
                    color: ui.theme.fontPrimaryColor
                }
            }
        }

        navigation.panel: root.navigationPanel
        navigation.order: zoomInButton.navigation.order + 1
        accessible.name: qsTrc("notation", "Zoom menu")

        menuModel: root.availableZoomList
        menuAnchorItem: ui.rootItem
        onHandleMenuItem: function(itemId) {
            root.changeZoomRequested(itemId)
        }
    }

    Row {
        visible: !root.touchFriendly
        Layout.leftMargin: 12
        Layout.fillHeight: true

        spacing: 1

        NumberInputField {
            id: zoomInputField

            anchors.verticalCenter: parent.verticalCenter

            live: false

            addLeadingZeros: false
            font: ui.theme.bodyFont

            navigation.panel: root.navigationPanel
            navigation.order: zoomOutButton.navigation.order + 1

            onValueEdited: function(newValue) {
                root.changeZoomPercentageRequested(newValue)
            }
        }

        StyledTextLabel {
            anchors.verticalCenter: parent.verticalCenter

            text: "%"
        }
    }

    MenuButton {
        id: menuButton
        visible: !root.touchFriendly
        Layout.leftMargin: root.touchFriendly ? 0 : 4
        Layout.preferredWidth: root.touchFriendly ? 0 : 20
        Layout.preferredHeight: 28
        height: 28

        icon: IconCode.SMALL_ARROW_DOWN

        navigation.panel: root.navigationPanel
        navigation.order: zoomMenuButton.navigation.order + 1
        accessible.name: qsTrc("notation", "Zoom menu")

        menuModel: root.availableZoomList
        menuAnchorItem: ui.rootItem
        onHandleMenuItem: function(itemId) {
            root.changeZoomRequested(itemId)
        }
    }
}
