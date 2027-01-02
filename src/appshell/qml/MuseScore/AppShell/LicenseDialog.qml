/*
 * SPDX-License-Identifier: GPL-3.0-only
 * 开源许可与版权声明（大伟鼓谱安卓移植版，MuseScore Studio 非官方安卓移植版）。
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents

StyledDialogView {
    id: root

    title: "开源许可与版权声明"

    contentHeight: Qt.platform.os === "android" ? 760 : 640
    contentWidth: 700

    property string licenseText: ""

    AboutModel {
        id: aboutModel
    }

    Component.onCompleted: {
        root.licenseText = aboutModel.licenseText()
        if (!root.licenseText.length) {
            root.licenseText = "许可证文本加载失败，请访问源代码仓库查看 GPL-3.0 许可全文。"
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        StyledTextLabel {
            Layout.fillWidth: true
            Layout.topMargin: 14
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            text: "本应用「MuseScore Studio 安卓版」基于 MuseScore Studio 开源源码修改，属于非官方修改版，与 MuseScore 官方无关联；修改日期：2027 年 1 月 2 日。\n"
                  + "本应用按 GNU General Public License version 3 发布；原版权归 MuseScore Limited 及其他贡献者所有，MuseScore 名称及相关标识归 MuseScore Limited 所有。\n"
                  + "完整源代码：https://github.com/780566922/MuseScore-Android"
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignLeft
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            color: "#22444444"
        }

        ScrollView {
            id: licenseScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.topMargin: 2
            clip: true
            contentWidth: availableWidth

            ScrollBar.vertical: StyledScrollBar {
                policy: ScrollBar.AsNeeded
            }

            Text {
                width: licenseScroll.availableWidth
                text: root.licenseText.length > 0 ? root.licenseText : "正在加载许可证文本…"
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
                color: ui.theme.fontPrimaryColor
                font: ui.theme.bodyFont
                lineHeight: 1.2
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
