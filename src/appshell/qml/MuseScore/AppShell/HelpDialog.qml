/*
 * SPDX-License-Identifier: GPL-3.0-only
 * Local in-app help for the Android community build (b站大伟鼓谱).
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Muse.Ui
import Muse.UiComponents

StyledDialogView {
    id: root

    title: "使用帮助"

    contentHeight: Qt.platform.os === "android" ? 760 : 640
    contentWidth: 660

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 12
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            clip: true

            Text {
                width: scroll.availableWidth
                wrapMode: Text.WordWrap
                textFormat: Text.RichText
                color: ui.theme.fontPrimaryColor
                text: "<style>
                         h3 { margin: 10px 0 4px 0; }
                         p, li { line-height: 150%; }
                       </style>
                       <h3>打开与保存</h3>
                       <ul>
                         <li>启动后进入乐谱库。点击「文件 → 打开」或首页「打开其他文件」，可以选择手机/平板上的 .mscz、.mscx、MusicXML 等乐谱。</li>
                         <li>编辑后点击「文件 → 保存」会写回原文件；「另存为」和「保存副本」会直接保存到系统「下载」目录。</li>
                         <li>在系统文件管理器或乐谱库的「下载」中即可看到已保存的乐谱。</li>
                       </ul>

                       <h3>导出</h3>
                       <ul>
                         <li>点击「文件 → 导出」，在格式下拉框中选择 PDF、PNG、SVG、MP3、WAV、OGG、FLAC、AAC、MIDI 或 MusicXML 等格式。</li>
                         <li>Android 版导出文件直接保存到系统「下载」目录，可在系统文件管理器中查看。</li>
                         <li>多页 PNG / SVG 导出会在文件名后自动加上 -1、-2 等页号。</li>
                       </ul>

                       <h3>编辑与播放</h3>
                       <ul>
                         <li>使用顶部工具栏切换选择模式、音符输入模式等。</li>
                         <li>顶部工具栏的「分谱」「混音器」「伴奏」按钮可以开关对应面板；底部播放栏可播放、暂停、回到开头和开关节拍器。</li>
                         <li>「视图」菜单中可以打开钢琴键盘、播放面板等；「编辑 → 偏好设置」中可以调整界面主题、音频输出、语言等常用选项。</li>
                         <li>平板默认进入全屏显示，隐藏顶部系统状态栏；需要临时显示状态栏时，可在「视图 → 全屏」切换。</li>
                       </ul>

                       <h3>伴奏音频</h3>
                       <ul>
                         <li>点击顶部工具栏的「伴奏」展开伴奏面板，再点面板里的「导入伴奏」选择 WAV、MP3、OGG、FLAC、M4A 等音频（也可以用「文件 → 添加音频文件…」）。</li>
                         <li>伴奏波形按小节、拍号和 BPM 对齐显示；网格会跟随乐谱的拍号与速度变化。播放乐谱时伴奏同步播放，可点顶部「伴奏」或面板右上角「收起」隐藏波形，音乐继续播放。</li>
                         <li>导入或更换伴奏后默认放大显示前 8 秒波形，方便直接对照鼓点调整位置；波形按整段音频的最大峰值等比铺满高度，小节线加粗、每拍用虚线标出；波形支持双指缩放、单指拖动平移、长按拖动改变伴奏起点，轻点波形可定位播放位置；右上角按钮可缩放或全览；波形顶部中央的「拖动调整高度」可上下拖动，把波形调高或压低。</li>
                         <li>伴奏以第一小节为基准对齐：向左拖过第一小节时，超出部分只做截断，从第一小节开始播放，不会改动音频文件；向右拖时，前面小节保持空白或只播放谱面声音，到伴奏所在位置再开始播放。</li>
                         <li>混音器中的「伴奏」轨道可以调节伴奏音量、静音和独奏。</li>
                         <li>在面板中选择「更换伴奏」可换一首伴奏；点旁边的垃圾桶按钮（或「文件 → 移除音频文件」）可移除已添加的伴奏。伴奏面板顶部工具栏的「将音频保存到工程文件里」默认勾选，决定保存 .mscz 时是否把伴奏一起写进工程文件：勾选后工程文件会明显增大，重新勾选时会弹出提示；取消勾选则工程里不保存音频，只记录本机原音频路径，工程文件很小。勾选状态下还可在右侧「压缩音频」二级开关里选择是否把超过 3MB 的伴奏压缩成 AAC（约 3MB 以内），开关状态会随工程一起保存。带音频的工程只有本安卓版能读出伴奏，官方 MuseScore 打开只能看到谱面。</li>
                       </ul>

                       <h3>版本更新</h3>
                       <ul>
                         <li>本应用由 b站大伟鼓谱 维护，版本号格式为「官方版本号-内部版本号」，例如 4.7.8-23。</li>
                         <li>打开「帮助 → 关于」可手动「检查更新」；有新版时点击「下载并安装」，应用会在内部下载安装包并拉起安卓系统安装界面。</li>
                         <li>导出的 .mscz 工程保持与官方最新稳定版 MuseScore 兼容，官方版可以正常打开。</li>
                       </ul>

                       <h3>常见问题</h3>
                       <ul>
                         <li><b>导出失败：</b>请确认存储空间充足；也可以换一个较短的文件名重试。</li>
                         <li><b>文件打不开：</b>确认文件扩展名是 .mscz、.mscx、.musicxml、.xml 或 .mid，部分特殊格式可能不受支持。</li>
                         <li><b>更新下载慢：</b>应用会自动尝试多条下载线路，请保持网络连接后重试。</li>
                         <li><b>反馈问题：</b>可以在 B 站「b站大伟鼓谱」私信，或在介绍视频下方留言。</li>
                       </ul>

                       <h3>隐私与权限</h3>
                       <p>乐谱和导出文件都保存在本机，不会上传到云端。应用仅在进行版本更新检查/下载时访问网络；文件访问权限仅用于读写乐谱和导出文件。</p>"
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            Layout.rightMargin: 16
            Layout.bottomMargin: 12
            spacing: 12

            FlatButton {
                text: qsTrc("global", "OK")
                onClicked: root.hide()
            }
        }
    }
}
