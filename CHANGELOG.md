# 更新日志

## 4.7.8-2

- 新增安卓桌面图标（使用 MuseScore Studio 图标，替代原先的默认空白图标）。
- 项目迁移到独立仓库 `780566922/MuseScore-Android`，补齐完整 README、构建说明和更新日志。
- 应用内更新源改为新仓库的 GitHub Releases。
- 安卓权限改由 `src/app/CMakeLists.txt` 的 `QT_ANDROID_PERMISSIONS` 声明；图标和 Manifest 放入仓库根目录 `android/`（`QT_ANDROID_PACKAGE_SOURCE_DIR`），提供 mipmap-mdpi 到 xxxhdpi 五套 `ic_launcher.png`，重新 configure 不丢失。

## 4.7.8-1

- 新增内置伴奏音频轨：WAV / MP3 / OGG / FLAC / M4A 导入，自动跟随谱面 BPM、拍号及中途变化对齐网格，随工程保存并支持导出混音。
- 关于页署名「b站大伟鼓谱」，唯一外链作者主页（B 站）；移除官方论坛、贡献、隐私等外链。
- 新增应用内版本检查：启动静默检查、手动检查、GitHub Releases 下载、SHA-256 校验、拉起系统安装。
- 帮助改为应用内本地中文帮助；首次启动向导本地化，移除官方视频链接。
- 修复安卓导出：PDF / WAV / PNG 等可正常保存到系统「下载」目录；处理 ColorOS `.wave` / `.vorbis` 后缀问题。
- 安卓隐藏「导出后打开目标文件夹」选项（系统无统一文件管理器入口）。
- 安卓隐藏插件菜单；VST3 不走原生路线，保留内置音色与伴奏播放器。
- 保留工程格式与官方 4.7.8 兼容（`MSC_VERSION 470` / `"4.70"`）。
