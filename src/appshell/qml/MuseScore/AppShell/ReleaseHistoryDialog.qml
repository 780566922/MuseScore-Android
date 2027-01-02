/*
 * SPDX-License-Identifier: GPL-3.0-only
 * In-app version history for the Android community build (b站大伟鼓谱).
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents

import MuseScore.AppShell

StyledDialogView {
    id: root

    title: "版本更新历史"

    contentHeight: Qt.platform.os === "android" ? 760 : 640
    contentWidth: 660

    AboutModel {
        id: historyModel
    }

    Component.onCompleted: {
        historyModel.onReleaseHistoryOpened()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 12
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            spacing: 12

            StyledTextLabel {
                Layout.fillWidth: true
                text: "当前版本：" + historyModel.museScoreVersion()
                font: ui.theme.bodyBoldFont
                horizontalAlignment: Text.AlignLeft
            }

            StyledTextLabel {
                visible: historyModel.releaseHistoryLoading
                text: "加载中…"
            }

            FlatButton {
                visible: !historyModel.releaseHistoryLoading
                text: "刷新"
                onClicked: {
                    historyModel.loadReleaseHistory()
                }
            }
        }

        StyledTextLabel {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            visible: historyModel.releaseHistoryError.length > 0
            text: "更新历史加载失败：" + historyModel.releaseHistoryError
            wrapMode: Text.WordWrap
            maximumLineCount: 3
            elide: Text.ElideRight
        }

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.topMargin: 4
            clip: true
            contentWidth: availableWidth

            ScrollBar.vertical: StyledScrollBar {
                policy: ScrollBar.AsNeeded
            }

            Column {
                width: scroll.availableWidth
                spacing: 12

                StyledTextLabel {
                    visible: historyModel.releaseHistoryLoading
                             && historyModel.releaseHistory.length === 0
                    text: "正在加载版本历史…"
                }

                StyledTextLabel {
                    visible: !historyModel.releaseHistoryLoading
                             && historyModel.releaseHistory.length === 0
                             && historyModel.releaseHistoryError.length === 0
                    text: "暂无版本更新记录"
                }

                Repeater {
                    model: historyModel.releaseHistory

                    delegate: Column {
                        width: scroll.availableWidth - 10
                        spacing: 6

                        RowLayout {
                            width: parent.width
                            spacing: 8

                            StyledTextLabel {
                                Layout.fillWidth: true
                                text: "v" + modelData.version
                                      + (modelData.version === historyModel.museScoreVersion() ? "（当前版本）" : "")
                                font: ui.theme.bodyBoldFont
                                horizontalAlignment: Text.AlignLeft
                            }

                            StyledTextLabel {
                                visible: (modelData.publishedAt || "").length > 0
                                text: modelData.publishedAt || ""
                            }
                        }

                        Text {
                            width: parent.width
                            text: (modelData.notes || "").length > 0 ? modelData.notes : "暂无更新说明"
                            wrapMode: Text.WordWrap
                            textFormat: Text.PlainText
                            color: ui.theme.fontPrimaryColor
                            font: ui.theme.bodyFont
                            lineHeight: 1.25
                        }

                        Rectangle {
                            width: parent.width
                            height: 1
                            color: "#22444444"
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            Layout.rightMargin: 16
            Layout.bottomMargin: 12
            spacing: 12

            FlatButton {
                text: qsTrc("global", "OK")
                onClicked: {
                    root.hide()
                }
            }
        }
    }
}
