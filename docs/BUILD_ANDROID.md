# 安卓版构建说明

本文记录 MuseScore Studio 安卓版（`arm64-v8a`）的构建方式。不同机器路径可能不同，请按实际环境替换。

## 环境要求

| 组件 | 版本 / 说明 |
|---|---|
| 主机 | macOS（Apple Silicon，交叉编译 Android arm64） |
| Qt | 6.10.2，`android_arm64_v8a` |
| Android SDK | platform 35、build-tools 35.0.0、platform-tools |
| NDK | 27.2.12479018 |
| 构建器 | CMake + Ninja |
| JDK | Gradle 可用的 JDK 17+ |

需要的环境变量（示例）：

```bash
export ANDROID_HOME="$HOME/Android/sdk"
export ANDROID_NDK_ROOT="$ANDROID_HOME/ndk/27.2.12479018"
export QT_ROOT="$HOME/Qt/6.10.2/android_arm64_v8a"
export QT_HOST_PATH="$HOME/Qt/6.10.2/macos"
export PATH="$ANDROID_HOME/platform-tools:$PATH"
```

## 首次配置

仓库根目录执行（以实际 Qt 路径为准）：

```bash
cmake -S . -B build.android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$QT_ROOT/lib/cmake/Qt6/qt.toolchain.cmake" \
  -DQT_HOST_PATH="$QT_HOST_PATH" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DMUSE_ENABLE_UNIT_TESTS=OFF
```

本项目的安卓关键配置集中在 `src/app/CMakeLists.txt`：

- `QT_ANDROID_PACKAGE_NAME org.musescore.studio.android`
- `QT_ANDROID_APP_NAME "MuseScore Studio"`
- `QT_ANDROID_PACKAGE_SOURCE_DIR android/`：使用仓库根目录 `android/` 下的自定义 `AndroidManifest.xml`、`build.gradle` 和 `res/mipmap-*/ic_launcher.png`（由 `share/icons/AppIcon/MS4_AppIcon_1024x1024.png` 生成）
- `QT_ANDROID_PERMISSIONS`：网络、读写存储、所有文件访问、安装 APK
- `QT_ANDROID_MIN_SDK_VERSION 26` / `QT_ANDROID_TARGET_SDK_VERSION 35`

> 旧版本构建时是在 `build.android/src/app/android-build/AndroidManifest.xml` 里手动加权限；现在权限由 CMake 的 `QT_ANDROID_PERMISSIONS` 写入，Manifest 与图标来自 `android/`，重新 configure 后都会保留。

## 增量编译

```bash
cd build.android
ninja -k 0 MuseScoreStudio
cp src/app/libMuseScoreStudio_arm64-v8a.so src/app/android-build/libs/arm64-v8a/
cd src/app/android-build
./gradlew assembleDebug --offline -q
```

APK 输出：

```text
build.android/src/app/android-build/build/outputs/apk/debug/android-build-debug.apk
```

## 版本号

修改根目录 `version.cmake`：

```cmake
set(MUSE_APP_VERSION_MAJOR "4")
set(MUSE_APP_VERSION_MINOR "7")
set(MUSE_APP_VERSION_PATCH "8")
set(MUSE_APP_VERSION_LABEL "13")  # 内部版本号：4.7.8-14
```

- 工程文件格式 `MSC_VERSION=470` / `"4.70"` 保持不变，不要高于官方 4.7.8。
- APK 的 `versionCode` 由 Qt 根据版本号生成（`470814` 对应 `4.7.8-14`）。

## 安装到设备

```bash
adb connect <平板 IP>:5555
adb install -r build.android/src/app/android-build/build/outputs/apk/debug/android-build-debug.apk
```

如果 ColorOS 弹出安装确认，按屏幕提示允许即可。卸载重装会丢失应用私有数据，但不会删除「下载」目录里的乐谱。

## 对外分发（GitHub Releases）

对外上传到 GitHub Releases 的 APK **必须**是 release 构建，不能上传 debug 包：

```bash
cd build.android/src/app/android-build
./gradlew assembleRelease --offline -q
```

输出：

```text
build.android/src/app/android-build/build/outputs/apk/release/android-build-release.apk
```

release 签名配置从本机的 `~/.android/musescore-android.properties` 读取（`storeFile`、`storePassword`、`keyAlias`、`keyPassword`），密钥文件不要提交到仓库。**必须长期保存并一直使用同一个签名密钥**，否则已安装用户无法覆盖升级。可用下面命令确认包状态：

```bash
apksigner verify --print-certs build.android/src/app/android-build/build/outputs/apk/release/android-build-release.apk
aapt2 dump badging build.android/src/app/android-build/build/outputs/apk/release/android-build-release.apk | grep -E "package:|debuggable"
```

release 包中不应出现 `application-debuggable`；所有 `lib/arm64-v8a/*.so` 的 ELF `p_align` 必须为 `0x4000`（16KB 页对齐）。

## 常见问题

**导出 WAV 失败或没有声音**

确认 CMake 配置里 `MUSE_MODULE_AUDIO_EXPORT` 为 ON，并且 `build.android/src/app/android-build/libs/arm64-v8a/` 下有 `libssl_3.so`、`libcrypto_3.so`。

**右键/打开文件没有反应**

安卓文件选择依赖 SAF / MediaStore，相关逻辑在 `src/framework/global/internal/interactive.cpp`。如果改了 `interactiveprovider.cpp` 的 `onClose` 逻辑，注意保留未注册对象保护。

**导出文件名后缀变成 `.wave` / `.vorbis`**

ColorOS 保存选择器的已知行为，已通过同目录 MediaStore 重建文件并写回正确扩展名兜底；不要改回直接使用 picker 返回的 URI。

**应用内更新没有提示**

更新源为 `https://api.github.com/repos/780566922/MuseScore-Android/releases/latest`。检查 `androidupdater.cpp` 的 `UPDATE_REPO` 是否指向新仓库，Release 的 tag 是否大于当前 `4.7.8-内部版本号`，资产名是否包含 `.apk` 和 `arm64`。

**打开工程提示需要保存**

从外部打开的旧版本 `.mscz` 可能被 MuseScore 判定需要重存，这是上游行为，不一定是安卓问题；保存前请确认是否要覆盖原文件。

## 调试

- 应用日志：`adb shell run-as org.musescore.studio.android ls -t files/logs | head`，再 `cat` 最新文件。
- 截图不要写入 `/sdcard`，否则会被 MediaStore 收录到相册：使用 `adb exec-out screencap -p > 本地.png`。
