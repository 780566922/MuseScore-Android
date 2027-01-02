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

    //! NOTE The dock separator is hard to grab on a touch screen, so the
    //! waveform exposes its own height drag grip in the toolbar row.
    signal heightResizeStarted()
    signal heightResizeRequested(real deltaY)

    readonly property int toolbarHeight: 28

    FontMetrics {
        id: fitButtonMetrics
        font: ui.theme.bodyFont
    }

    anchors.fill: parent

    //! NOTE A dedicated toolbar row between the panel tab bar and the
    //! waveform. Buttons and switches live here instead of floating on the
    //! waveform, so they never cover the wave or its bar numbers.
    Rectangle {
        id: toolbar

        z: 20
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.toolbarHeight
        color: ui.theme.backgroundPrimaryColor

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: ui.theme.strokeColor
            opacity: 0.5
        }

        RowLayout {
            id: leftControls

            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4

            FlatButton {
                id: importButton

                height: 26
                Layout.preferredHeight: 26
                transparent: true
                //! NOTE Icon and label on one line inside the toolbar row.
                //! FlatButton stacks them vertically by default, which made this
                //! button (and the collapse button) taller than every neighbour
                //! and pushed the row out of shape.
                orientation: Qt.Horizontal
                icon: IconCode.AUDIO
                iconFont: ui.theme.toolbarIconsFont
                text: track.hasClip ? qsTrc("notation", "更换伴奏") : qsTrc("notation", "导入伴奏")
                toolTipTitle: qsTrc("notation", "选择伴奏音频文件")
                accessible.name: text

                onClicked: {
                    track.importAudio()
                }
            }

            FlatButton {
                id: removeButton

                visible: track.hasClip
                width: height
                height: 26
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
                transparent: true
                icon: IconCode.DELETE_TANK
                iconFont: ui.theme.toolbarIconsFont
                toolTipTitle: qsTrc("notation", "移除伴奏")
                accessible.name: qsTrc("notation", "移除伴奏")

                onClicked: {
                    track.requestRemoveClip()
                }
            }

            //! NOTE Both saving options live behind one gear instead of
            //! stretching the toolbar with two long checkboxes. Putting them
            //! together also makes clear they only affect how audio is stored
            //! in the project, not how it is played right now.
            FlatButton {
                id: audioSettingsButton

                visible: track.hasClip
                width: height
                height: 26
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
                transparent: true
                icon: IconCode.SETTINGS_COG
                iconFont: ui.theme.toolbarIconsFont
                toolTipTitle: qsTrc("notation", "伴奏保存设置")
                accessible.name: qsTrc("notation", "伴奏保存设置")

                onClicked: {
                    audioSettingsPopup.toggleOpened()
                }

                StyledPopupView {
                    id: audioSettingsPopup

                    anchorItem: ui.rootItem
                    contentWidth: 380
                    contentHeight: audioSettingsColumn.implicitHeight + 32
                    placementPolicies: PopupView.PreferBelow
                    openPolicies: PopupView.NoActivateFocus

                    ColumnLayout {
                        id: audioSettingsColumn

                        anchors.fill: parent
                        spacing: 6

                        StyledTextLabel {
                            Layout.fillWidth: true
                            Layout.bottomMargin: 4
                            text: qsTrc("notation", "伴奏保存")
                            font: ui.theme.largeBodyBoldFont
                            horizontalAlignment: Text.AlignLeft
                        }

                        CheckBox {
                            id: packToggle

                            Layout.fillWidth: true
                            height: 28
                            boxSize: 18
                            text: qsTrc("notation", "将音频保存到工程文件里")
                            checked: track.packAudioClipEnabled
                            onClicked: {
                                track.requestPackAudioClipEnabled(!checked)
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            Layout.leftMargin: 26
                            Layout.bottomMargin: 8
                            text: qsTrc("notation", "打开：伴奏会存进工程文件，换设备打开也有声音。\n关闭：只在工程里记录音频位置。")
                            color: ui.theme.fontPrimaryColor
                            opacity: 0.72
                            font: ui.theme.bodyFont
                            wrapMode: Text.WordWrap
                        }

                        CheckBox {
                            id: compressToggle

                            Layout.fillWidth: true
                            height: 28
                            boxSize: 18
                            enabled: track.packAudioClipEnabled
                            text: qsTrc("notation", "压缩音频（减小工程体积）")
                            checked: track.compressAudioClipEnabled
                            onClicked: {
                                if (enabled) {
                                    track.compressAudioClipEnabled = !checked
                                }
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            Layout.leftMargin: 26
                            text: qsTrc("notation", "只在保存到工程文件时生效：把嵌入的音频转成更小的 AAC，工程文件会明显变小。不会改动你原来的音频文件。")
                            color: ui.theme.fontPrimaryColor
                            opacity: 0.72
                            font: ui.theme.bodyFont
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }
        }

        //! NOTE Touch-friendly height grip: drag up to make the waveform taller,
        //! drag down to return it to a more compact strip. It sits between the
        //! left and right control groups instead of blindly centring on the
        //! panel, so it cannot overlap the switches on narrow phone screens.
        Rectangle {
            id: heightGrip

            anchors.verticalCenter: parent.verticalCenter
            x: Math.max(8 + leftControls.implicitWidth + 6,
                        Math.min(toolbar.width - 8 - rightControls.implicitWidth - 6 - width,
                                 Math.round((toolbar.width - width) / 2)))

            width: heightGripLabel.implicitWidth + 18
            height: 24
            radius: 12

            visible: track.hasClip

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

            //! NOTE The waveform track accepts raw touch events, so a plain
            //! MouseArea on this grip never sees a finger on Android. A
            //! MultiPointTouchArea is a touch item itself and sits above the
            //! track, so the grip works with fingers and with a mouse.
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

        //! NOTE Zooming is done with the wheel, or by pinching on a trackpad, but
        //! a panel can swallow a wheel, so there is a way to do it by hand as
        //! well. Collapsing the strip stays next to the zoom controls.
        RowLayout {
            id: rightControls

            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4

            visible: track.hasClip

            FlatButton {
                id: returnToPlayheadButton

                height: 26
                Layout.preferredHeight: 26
                transparent: true
                orientation: Qt.Horizontal
                icon: IconCode.PLAYHEAD
                iconFont: ui.theme.toolbarIconsFont
                text: qsTrc("notation", "回到播放头")
                toolTipTitle: qsTrc("notation", "把波形移回播放头位置")
                accessible.name: qsTrc("notation", "回到播放头")

                onClicked: {
                    track.returnToPlayhead()
                }
            }

            FlatButton {
                icon: IconCode.ZOOM_OUT
                iconFont: ui.theme.toolbarIconsFont

                width: height
                height: 26
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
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
                height: 26
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
                transparent: true

                toolTipTitle: qsTrc("notation", "放大")
                accessible.name: qsTrc("notation", "放大")

                onClicked: {
                    track.zoomIn()
                }
            }

            FlatButton {
                id: fitButton

                text: qsTrc("notation", "全览")

                height: 26
                Layout.preferredHeight: 26
                //! NOTE A text-only FlatButton carries a 132dp minimum width,
                //! which left a hole between "全览" and the zoom buttons. Size it
                //! to its label plus the standard 12dp horizontal padding.
                Layout.preferredWidth: fitButtonMetrics.advanceWidth(fitButton.text) + 24
                transparent: true

                toolTipTitle: qsTrc("notation", "全览整段伴奏")
                accessible.name: qsTrc("notation", "全览整段伴奏")

                onClicked: {
                    track.zoomToFit()
                }
            }

            StyledTextLabel {
                Layout.leftMargin: 2
                Layout.minimumWidth: 44

                text: track.zoomPercentage + "%"
                color: ui.theme.fontPrimaryColor
                horizontalAlignment: Text.AlignRight
            }
        }
    }

    AudioClipTrackView {
        id: track

        anchors.top: toolbar.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom

        backgroundColor: ui.theme.backgroundPrimaryColor
        clipColor: ui.theme.accentColor
        // Medium blue for the wave, clearly apart from the neutral grid and
        // the dark measure numbers on the ruler strip.
        waveColor: Qt.darker(ui.theme.accentColor, 1.55)
        barLineColor: Qt.rgba(ui.theme.fontPrimaryColor.r, ui.theme.fontPrimaryColor.g,
                              ui.theme.fontPrimaryColor.b, 0.55)
        beatLineColor: Qt.rgba(ui.theme.fontPrimaryColor.r, ui.theme.fontPrimaryColor.g,
                               ui.theme.fontPrimaryColor.b, 0.20)
        markerColor: ui.theme.accentColor
        labelColor: ui.theme.fontPrimaryColor
        playbackCursorColor: ui.theme.accentColor
    }

    StyledTextLabel {
        anchors.centerIn: track
        visible: !track.hasClip
        text: qsTrc("notation", "还没有伴奏音频，点击左上角“导入伴奏”添加")
        color: ui.theme.fontPrimaryColor
    }

    //! NOTE A persistent hint, because touch users cannot discover a long-press
    //! gesture (or two-finger pinch) from a tooltip that never appears.
    Rectangle {
        z: 10
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        //! NOTE Clear of the waveform overview scrollbar, which floats above
        //! the bottom edge out of the system gesture strip.
        anchors.leftMargin: 5
        anchors.bottomMargin: 22
        height: 24
        width: hintLabel.implicitWidth + 14
        radius: 12
        color: ui.theme.backgroundPrimaryColor
        opacity: 0.82
        visible: track.hasClip

        StyledTextLabel {
            id: hintLabel

            anchors.centerIn: parent
            text: qsTrc("notation", "双指缩放 · 长按波形拖动调整位置")
            color: ui.theme.fontPrimaryColor
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton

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
