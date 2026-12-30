/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents
import MuseScore.NotationScene

Item {
    id: root

    property NavigationSection navigationSection: null
    property int contentNavigationPanelOrderStart: 1

    //! NOTE Folding the waveform away does not touch the clip: the music keeps
    //! playing, only the track is out of the way. The panel is shrunk down to a
    //! slim bar with a button to bring it back.
    property bool collapsed: false

    //! NOTE The dock separator is hard to grab on a touch screen, so the
    //! waveform exposes its own height drag grip at the top edge.
    signal heightResizeStarted()
    signal heightResizeRequested(real deltaY)

    anchors.fill: parent

    AudioClipTrackView {
        id: track

        anchors.fill: parent
        visible: !root.collapsed

        backgroundColor: ui.theme.backgroundPrimaryColor
        clipColor: ui.theme.accentColor
        waveColor: ui.theme.fontPrimaryColor
        barLineColor: Qt.rgba(ui.theme.fontPrimaryColor.r, ui.theme.fontPrimaryColor.g,
                              ui.theme.fontPrimaryColor.b, 0.62)
        beatLineColor: Qt.rgba(ui.theme.fontPrimaryColor.r, ui.theme.fontPrimaryColor.g,
                               ui.theme.fontPrimaryColor.b, 0.36)
        markerColor: ui.theme.accentColor
        labelColor: ui.theme.fontPrimaryColor
        playbackCursorColor: ui.theme.accentColor
    }

    StyledTextLabel {
        anchors.centerIn: parent
        visible: !root.collapsed && !track.hasClip
        text: qsTrc("notation", "还没有伴奏音频，点击左上角“导入伴奏”添加")
        color: ui.theme.fontPrimaryColor
    }

    //! NOTE The panel can be opened before a clip exists, so it must carry its
    //! own import entry instead of relying only on dragging a file onto the
    //! score.
    Rectangle {
        id: importButtonBox

        z: 10
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 4
        height: 26
        width: importButton.implicitWidth + 8
        radius: 3
        color: ui.theme.backgroundPrimaryColor
        opacity: 0.9
        visible: !root.collapsed

        FlatButton {
            id: importButton

            anchors.centerIn: parent
            height: 24
            transparent: true
            icon: IconCode.AUDIO
            iconFont: ui.theme.toolbarIconsFont
            text: track.hasClip ? qsTrc("notation", "更换伴奏") : qsTrc("notation", "导入伴奏")
            toolTipTitle: qsTrc("notation", "选择伴奏音频文件")
            accessible.name: text

            onClicked: {
                track.importAudio()
            }
        }
    }

    //! NOTE Whether an oversized accompaniment gets compressed when packed into
    //! the project file. Kept beside the import button at the top-left and saved
    //! in the project, so a slower device can turn it off for faster saves.
    Rectangle {
        id: compressToggleBox

        z: 9
        anchors.top: parent.top
        anchors.left: importButtonBox.right
        anchors.topMargin: 4
        anchors.leftMargin: 4
        height: 26
        width: compressToggle.implicitWidth + 16
        radius: 3
        color: ui.theme.backgroundPrimaryColor
        opacity: 0.9
        visible: !root.collapsed && track.hasClip

        CheckBox {
            id: compressToggle

            anchors.centerIn: parent
            height: 24
            text: qsTrc("notation", "压缩伴奏（实验）")
            checked: track.compressAudioClipEnabled
            onClicked: {
                track.compressAudioClipEnabled = !checked
            }
        }
    }

    //! NOTE A persistent hint, because touch users cannot discover a long-press
    //! gesture (or two-finger pinch) from a tooltip that never appears.
    Rectangle {
        z: 10
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 5
        height: 24
        width: hintLabel.implicitWidth + 14
        radius: 12
        color: ui.theme.backgroundPrimaryColor
        opacity: 0.82
        visible: !root.collapsed && track.hasClip

        StyledTextLabel {
            id: hintLabel

            anchors.centerIn: parent
            text: qsTrc("notation", "双指缩放 · 长按波形拖动调整位置")
            color: ui.theme.fontPrimaryColor
        }
    }

    //! NOTE Touch-friendly height grip: drag up to make the waveform taller, drag
    //! down to return it to a more compact strip.
    Rectangle {
        id: heightGrip

        z: 9
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 3

        width: heightGripLabel.implicitWidth + 20
        height: 26
        radius: 13

        visible: track.hasClip && !root.collapsed

        color: ui.theme.backgroundPrimaryColor
        opacity: 0.88
        border.width: 1
        border.color: ui.theme.strokeColor

        StyledTextLabel {
            id: heightGripLabel

            anchors.centerIn: parent
            text: qsTrc("notation", "拖动调整高度")
            color: ui.theme.fontPrimaryColor
        }

        //! NOTE The waveform track fills the whole panel and accepts raw touch
        //! events, so a plain MouseArea on this grip never sees a finger on
        //! Android. A MultiPointTouchArea is a touch item itself and sits above
        //! the track, so the grip works with fingers and with a mouse.
        MultiPointTouchArea {
            id: heightGripTouch

            anchors.fill: parent
            mouseEnabled: true

            property real pressSceneY: 0

            //! NOTE Use scene coordinates: the panel grows while the grip is
            //! dragged, so even the grip's own y moves and a local delta would
            //! under-report the finger travel (the panel grew at half speed).
            function sceneYOf(touchPoint) {
                return heightGripTouch.mapToItem(null, touchPoint.x, touchPoint.y).y
            }

            onPressed: function(touchPoints) {
                if (touchPoints.length < 1) {
                    return
                }
                pressSceneY = sceneYOf(touchPoints[0])
                heightGrip.opacity = 1.0
                root.heightResizeStarted()
            }

            onUpdated: function(touchPoints) {
                if (touchPoints.length < 1) {
                    return
                }
                root.heightResizeRequested(pressSceneY - sceneYOf(touchPoints[0]))
            }

            onReleased: function(touchPoints) {
                heightGrip.opacity = 0.88
            }

            onCanceled: function(touchPoints) {
                heightGrip.opacity = 0.88
            }
        }
    }

    //! NOTE The collapsed strip: the music is still there, so keep a clear way
    //! to unfold the waveform again.
    Rectangle {
        id: collapsedBar

        z: 20
        anchors.fill: parent
        visible: root.collapsed
        color: ui.theme.backgroundPrimaryColor

        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.collapsed = false
            }
        }

        FlatButton {
            anchors.centerIn: parent
            icon: IconCode.ARROW_UP
            iconFont: ui.theme.toolbarIconsFont
            text: qsTrc("notation", "伴奏波形已收起 · 点击展开")
            transparent: true
            onClicked: {
                root.collapsed = false
            }
        }
    }

    //! NOTE Zooming is done with the wheel, or by pinching on a trackpad, but a
    //! panel can swallow a wheel, so there is a way to do it by hand as well.
    Rectangle {
        id: zoomControls

        z: 10
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 4
        anchors.rightMargin: 24

        width: zoomControlsRow.implicitWidth + 8
        height: 28

        visible: track.hasClip && !root.collapsed

        color: ui.theme.backgroundPrimaryColor
        opacity: 0.85
        radius: 3

        RowLayout {
            id: zoomControlsRow

            anchors.centerIn: parent
            spacing: 2

            FlatButton {
                icon: IconCode.ARROW_DOWN
                iconFont: ui.theme.toolbarIconsFont

                height: 24
                transparent: true
                text: qsTrc("notation", "收起")

                toolTipTitle: qsTrc("notation", "收起波形条（音乐继续播放）")
                accessible.name: qsTrc("notation", "收起波形条")

                onClicked: {
                    root.collapsed = true
                }
            }

            FlatButton {
                icon: IconCode.ZOOM_OUT
                iconFont: ui.theme.toolbarIconsFont

                width: height
                height: 24
                transparent: true

                toolTipTitle: qsTrc("notation", "缩小")
                accessible.name: qsTrc("notation", "缩小")

                onClicked: {
                    track.zoomOut()
                }
            }

            FlatButton {
                icon: IconCode.ZOOM_IN
                iconFont: ui.theme.toolbarIconsFont

                width: height
                height: 24
                transparent: true

                toolTipTitle: qsTrc("notation", "放大")
                accessible.name: qsTrc("notation", "放大")

                onClicked: {
                    track.zoomIn()
                }
            }

            FlatButton {
                text: qsTrc("notation", "全览")

                height: 24
                transparent: true

                toolTipTitle: qsTrc("notation", "全览整段伴奏")
                accessible.name: qsTrc("notation", "全览整段伴奏")

                onClicked: {
                    track.zoomToFit()
                }
            }

            StyledTextLabel {
                Layout.leftMargin: 2

                text: track.zoomPercentage + "%"
                color: ui.theme.fontPrimaryColor
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        enabled: !root.collapsed

        onClicked: function(mouse) {
            if (!track.hasClip) {
                return
            }

            contextMenuModel.loadAudioClipItems()
            contextMenuLoader.show(Qt.point(mouse.x, mouse.y), contextMenuModel.items)
        }
    }

    NotationContextMenuModel {
        id: contextMenuModel
    }

    ContextMenuLoader {
        id: contextMenuLoader

        onHandleMenuItem: function(itemId) {
            contextMenuModel.handleMenuItem(itemId)
        }
    }
}
