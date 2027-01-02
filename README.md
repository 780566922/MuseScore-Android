# MuseScore Studio 安卓版

<p align="center">
  <img src="share/icons/AppIcon/MS4_AppIcon_128x128.png" width="96" alt="MuseScore Studio 安卓版图标">
</p>

<p align="center">
  <b>把桌面版 MuseScore Studio 4.7.8 硬移植到安卓平板 / 手机</b><br>
  社区维护：<a href="https://space.bilibili.com/65320474">b站大伟鼓谱</a>
</p>

<p align="center">
  <a href="https://github.com/780566922/MuseScore-Android/releases/latest"><img src="https://img.shields.io/github/v/release/780566922/MuseScore-Android?label=最新版本" alt="Release"></a>
  <img src="https://img.shields.io/badge/Android-8.0%2B%20arm64-3ddc84.svg" alt="Android 8.0+ arm64">
  <img src="https://img.shields.io/badge/MuseScore-4.7.8-016cff.svg" alt="MuseScore 4.7.8">
  <a href="LICENSE.txt"><img src="https://img.shields.io/badge/License-GPLv3-blue.svg" alt="License GPLv3"></a>
</p>

---

## 这是什么

**MuseScore Studio 安卓版** 由 [MuseScore Studio](https://github.com/musescore/MuseScore) 4.7.8 桌面版源码移植而来，不是官方安卓应用，也不是简化的手机版。打开后就是完整的桌面端界面：顶部菜单栏、工具栏、乐谱视图、混音器、播放面板、导出对话框都按桌面版逻辑保留，针对平板触屏和横屏使用做了适配。

本项目最初是为架子鼓教学、制谱和考级伴奏播放做的安卓移植，目前在一加平板 3 Pro（ColorOS）上持续开发和真机测试，也适用于其他 Android 8.0+ 的 arm64 平板/手机。

> 本项目的工程文件格式与官方 MuseScore Studio 4.7.8 兼容（`MSC_VERSION=470` / `"4.70"`），不会生成高于官方 4.7.8 的工程文件；更高版本的官方工程文件不能保证在安卓版打开。

## 主要功能

- **完整桌面界面**：文件 / 编辑 / 视图 / 添加 / 格式 / 工具 / 帮助菜单，支持键盘鼠标和触屏操作。
- **制谱与编辑**：新建乐谱、音符输入、选中/复制/粘贴、撤销重做、属性面板、乐谱页面视图与连续视图。
- **打开与保存**：支持 `.mscz`、`.mscx`、MusicXML 等格式；可直接读写系统「下载」等目录里的文件。
- **导出**：PDF、PNG、SVG、WAV、MP3、OGG、FLAC、AAC、MIDI、MusicXML 等。安卓上导出文件保存到系统「下载」目录。
- **播放**：内置 MuseScore 音色库（MS Basic）和音频引擎，支持播放、暂停、回到开头、节拍器、混音器、钢琴键盘。
- **内置伴奏音频轨**：文件 → 添加音频文件…，支持 WAV / MP3 / OGG / FLAC / M4A；波形网格和小节位置自动跟随谱面 BPM、拍号及中途变化，不需要手动填 BPM；导入后默认放大显示前 8 秒，方便直接对齐。伴奏是否保存进工程文件由顶部工具栏「将音频保存到工程文件里」开关控制；勾选时可用二级开关「压缩音频」把超过 3 MB 的伴奏压到约 3 MB 以内。带音频的工程仅本安卓版可读取伴奏，官方版本只能看到谱面。
- **本地帮助**：帮助 → 使用帮助，内置中文操作说明，不依赖官方在线手册。
- **应用内版本更新**：关于 → 检查更新；发现新版本后可应用内下载 APK、SHA-256 校验并拉起系统安装。
- **中文界面**：内置简体中文翻译，首次启动向导和帮助文案均针对安卓本地化。

## 下载与安装

1. 打开本仓库的 [Releases](https://github.com/780566922/MuseScore-Android/releases/latest) 页面。
2. 下载最新版本的 APK（文件名类似 `MuseScore-Studio-Android-arm64-v4.7.8-14.apk`）。
3. 在平板上点击 APK 安装；如果系统提示「允许安装未知来源应用」，按提示允许一次即可。
4. 首次启动时按提示授予「所有文件访问权限」，否则无法直接读写「下载」目录里的乐谱和导出文件。
5. 也可以连接电脑用 adb 安装：

   ```bash
   adb install -r MuseScore-Studio-Android-arm64-v4.7.8-14.apk
   ```

**系统要求**：Android 8.0（API 26）及以上，`arm64-v8a` 设备；建议平板横屏使用。目前只在 ColorOS / 一加平板 3 Pro 上完成完整真机验证。

## 使用说明

### 打开、保存与导出

- **打开乐谱**：`文件 → 打开`，或首页「打开其他文件」，在系统文件选择器里选择 `/Download` 等目录下的 `.mscz` / `.mscx` / MusicXML。
- **保存**：`文件 → 保存` 写回原文件；`另存为` 可选择新位置。
- **导出**：`文件 → 导出`，选择格式后点「导出」，文件直接保存到系统「下载」目录。安卓上不显示「导出后打开目标文件夹」选项（系统自带文件管理器没有统一的目录打开入口）。
- 导出多页 PNG / SVG 会自动在文件名后追加 `-1`、`-2` 等页码。

### 添加伴奏音频

- `文件 → 添加音频文件…`，选择 WAV / MP3 / OGG / FLAC / M4A。
- 顶部工具栏点「伴奏」展开伴奏面板，点「导入伴奏」选择音频后显示波形；小节线、拍号和网格按当前乐谱的 BPM 与拍号自动对齐，中途变拍也会跟随。拖动波形顶部中央的「拖动调整高度」可以调高/压低波形，点「收起」可折叠成细条。导入或更换伴奏后默认放大显示前 8 秒波形。伴奏以第一小节为基准：向左拖过第一小节时超出部分只做截断、从第一小节开始播放，不会改动音频文件；向右拖时前面小节保持空白或只播放谱面声音，到对应位置再开始播放。
- 默认勾选「将音频保存到工程文件里」，音频会打包进 `.mscz` 工程文件（`Audio/` 目录），换设备打开不会丢伴奏；关闭后工程里不保存音频，只记录本机原文件路径，工程文件很小。勾选状态下可再选择「压缩音频」，超过 3 MB 的伴奏会压到约 3 MB 以内。
- 带伴奏的工程只有本安卓移植版能读出音频波形并播放；用官方 MuseScore 或电脑版打开只能看到谱面，读不到伴奏。
- 移除伴奏：点工具栏的垃圾桶按钮（`文件 → 移除音频文件` 也可以）。

### 版本更新

- 打开 `帮助 → 关于` 会自动检查一次更新；启动 3 秒后也会静默检查，有新版本时自动弹出关于窗口。
- 点击「下载并安装」，下载完成并校验 SHA-256 后会自动拉起安卓系统安装界面。
- 不想升级某个版本可以点「忽略此版本」。
- 更新源为本仓库的 GitHub Releases，仓库迁移或改名时需要同步修改 `androidupdater.cpp` 里的仓库地址。

### 反馈

- B 站主页：[b站大伟鼓谱](https://space.bilibili.com/65320474)
- 有问题可以在 B 站私信，或在介绍视频下方留言。

## 版本号规则

- 对外版本号采用 `官方版本号-内部版本号` 的短杠格式，例如 `4.7.8-1`、`4.7.8-2`。
- 前半部分永远不超过官方最新版本（当前为 `4.7.8`），保证导出的工程文件官方新版本也能打开；后半部分是本项目自己的更新计数。
- 工程文件内部版本保持官方 `4.7.8` / `MSC_VERSION 470` 不变，仅安卓 APK 的 `versionName` 递增内部版本号。

## 从源码构建

当前开发环境为 macOS + Qt 6.10.2（Android arm64）+ Android SDK 35 + NDK 27 + Ninja，构建产物为 `arm64-v8a` debug APK。完整步骤、依赖、签名和常见问题见：

- [docs/BUILD_ANDROID.md](docs/BUILD_ANDROID.md)

简要流程：

```bash
# 1. 配置（首次）
cmake -S . -B build.android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$QT_ROOT/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake" \
  -DQT_HOST_PATH="$QT_HOST_PATH" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DMUSE_ENABLE_UNIT_TESTS=OFF

# 2. 编译 native 库
cd build.android && ninja -k 0 MuseScoreStudio

# 3. 打包 Release APK（对外分发用）
cp src/app/libMuseScoreStudio_arm64-v8a.so src/app/android-build/libs/arm64-v8a/
cd src/app/android-build && ./gradlew assembleRelease --offline -q

# APK 位置：
# build.android/src/app/android-build/build/outputs/apk/release/android-build-release.apk
```

对外上传到 GitHub Releases 的必须是上面的 release 包（`debuggable=false`，正式签名）；调试时可继续用 `assembleDebug`，但不要上传 debug 包。

应用图标与安卓权限在 `src/app/CMakeLists.txt` 中通过 Qt 的 `QT_ANDROID_APP_ICON`、`QT_ANDROID_PERMISSIONS` 属性声明，重新 configure 不会丢失。

## 目录结构（主要改动）

| 路径 | 说明 |
|---|---|
| `src/appshell/qml/MuseScore/AppShell/AboutDialog.qml` | 关于页：作者、作者主页、版本更新 |
| `src/appshell/qml/MuseScore/AppShell/HelpDialog.qml` | 本地「使用帮助」 |
| `src/appshell/qml/MuseScore/AppShell/androidupdater.{h,cpp}` | 检查更新、多线路下载、SHA-256 校验、拉起安装 |
| `src/appshell/qml/MuseScore/AppShell/FirstLaunchSetup/` | 首启向导安卓本地化 |
| `src/project/.../Export/ExportOptionsView.qml` | 导出选项（安卓隐藏打开文件夹） |
| `src/framework/global/internal/interactive.cpp` | Android SAF / MediaStore 文件打开、保存、导出兜底 |
| `src/framework/audio/engine/internal/codecs/` | WAV / MP3 / OGG / FLAC / AAC 解码 |
| `src/notationscene/qml/MuseScore/NotationScene/audiocliptrack/` | 伴奏音频轨显示与网格对齐 |
| `src/playback/internal/audioclipresolver.*` | 伴奏音频解析与播放 |
| `src/app/CMakeLists.txt`、`version.cmake` | 安卓包名/图标/权限、版本号 |

更详细的移植记录、已知问题和构建踩坑见 [AGENT-HANDOFF.md](AGENT-HANDOFF.md) 与 [CHANGELOG.md](CHANGELOG.md)。

## 已知限制

- 仅提供 `arm64-v8a` 构建，不具备 `armeabi-v7a` / `x86_64` 版本。
- 安卓不支持 VST3 插件，插件菜单已在安卓隐藏；内置音色和伴奏播放器可正常使用。
- 安卓上「导出后打开目标文件夹」已隐藏；导出后请到系统文件管理器的「下载」目录查看。
- 打印、部分桌面端高级功能未在安卓上逐一验证；完整回归清单见 `AGENT-HANDOFF.md`。
- 应用内更新依赖 GitHub Releases；网络受限时下载会按内置镜像线路依次重试。

## 开源协议与致谢

- 本项目基于 [MuseScore Studio](https://github.com/musescore/MuseScore)（Copyright MuseScore Limited and others）修改，按 **GNU General Public License v3.0** 发布，详见 [LICENSE.txt](LICENSE.txt)。
- MuseScore 名称及相关标识归 MuseScore Limited 所有；本项目是非官方社区安卓移植版。
- 感谢 MuseScore 开源社区以及所有上游依赖的作者。
- 安卓移植、伴奏音频轨、中文帮助与更新功能由 **b站大伟鼓谱** 维护。
