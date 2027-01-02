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
#include "interactive.h"

#include <QUrl>

#include <QMainWindow>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QMap>
#include <QSpacerItem>
#include <QGridLayout>
#include <QDesktopServices>

#ifdef Q_OS_MAC
#include "platform/macos/macosinteractivehelper.h"
#elif defined(Q_OS_WIN)
#include <QDir>
#include <QProcess>
#include "platform/win/wininteractivehelper.h"
#elif defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QHash>
#include <QJniEnvironment>
#include <QJniObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#endif

#include "translation.h"
#include "io/path.h"
#include "log.h"

using namespace muse;

#ifdef Q_OS_ANDROID
//! Qt's Android file dialog uses the Storage Access Framework and returns
//! content:// URIs. MuseScore's project I/O needs real local paths with a known
//! suffix, so copy opened documents into app-private storage and stage saved
//! documents there, writing the finished bytes back to the SAF URI afterwards.
static const QString SAF_STAGING_DIR
    = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/saf_staging";
static const QString SAF_OPEN_DIR
    = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/saf_open";

struct SafSaveTarget {
    QString uri;
    QString placeholderUri;
};

static QHash<QString, SafSaveTarget> s_safSaveTargets;
static int s_safOpenSeq = 0;

static QJniObject androidSafUri(const QString& uriStr)
{
    return QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(uriStr).object<jstring>());
}

static QJniObject androidSafResolver()
{
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    return context.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
}

static void androidSafClearException(QJniEnvironment& env)
{
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

static bool androidSafClearException(QJniEnvironment& env, bool ret)
{
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        return false;
    }
    return ret;
}

static QString androidSafDisplayName(const QString& uriStr)
{
    // ExternalStorageProvider URIs don't grant query permission to the app.
    if (uriStr.contains("com.android.externalstorage.documents/document/")) {
        return QString();
    }

    QJniEnvironment env;
    QJniObject uri = androidSafUri(uriStr);
    QJniObject resolver = androidSafResolver();
    if (!uri.isValid() || !resolver.isValid()) {
        return QString();
    }

    QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
        uri.object<jobject>(), nullptr, nullptr, nullptr, nullptr);
    androidSafClearException(env);
    if (!cursor.isValid()) {
        return QString();
    }

    QString name;
    if (cursor.callMethod<jboolean>("moveToFirst")) {
        jint col = cursor.callMethod<jint>("getColumnIndex", "(Ljava/lang/String;)I",
                                           QJniObject::fromString("_display_name").object<jstring>());
        if (col >= 0) {
            name = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", col).toString();
        }
    }
    cursor.callMethod<void>("close");
    androidSafClearException(env);
    return name;
}

//! Extract the MediaStore file id from the URI flavours ColorOS pickers return:
//! content://media/external/file/<id>,
//! content://com.android.providers.media.documents/document/image%3A<id>
//! (also video/audio/file/msf prefixes) or legacy document%3A<id>.
static QString androidMediaStoreIdFromUri(const QString& uriStr)
{
    static const QRegularExpression reFile("^content://media/external/file/(\\d+)$");
    QRegularExpressionMatch m = reFile.match(uriStr);
    if (m.hasMatch()) {
        return m.captured(1);
    }
    static const QRegularExpression reDoc("documents/document/(?:[A-Za-z]+(?:%3A|:))?(\\d+)$");
    m = reDoc.match(uriStr);
    if (m.hasMatch()) {
        return m.captured(1);
    }
    static const QRegularExpression reLegacy("document(?:%3A|:)(\\d+)");
    m = reLegacy.match(uriStr);
    if (m.hasMatch()) {
        return m.captured(1);
    }
    return QString();
}

//! Resolve the MediaStore folder (e.g. "Download/") of a picker-returned document
//! URI (or a MediaStore file URI) so a correctly named replacement document
//! lands in the same place and the built-in file browser can be pointed at it.
static QString androidSafRelativePathForUri(const QString& uriStr)
{
    const QString docId = androidMediaStoreIdFromUri(uriStr);
    if (docId.isEmpty()) {
        return QString();
    }

    QJniEnvironment env;
    QJniObject resolver = androidSafResolver();
    QJniObject collection = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;", QJniObject::fromString("external").object<jstring>());
    if (!resolver.isValid() || !collection.isValid()) {
        return QString();
    }

    QJniObject idArg = QJniObject::fromString(docId);
    jobjectArray selectionArgs = env->NewObjectArray(1, env->FindClass("java/lang/String"), nullptr);
    env->SetObjectArrayElement(selectionArgs, 0, idArg.object<jstring>());
    QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
        collection.object<jobject>(), nullptr,
        QJniObject::fromString("_id=?").object<jstring>(), selectionArgs, nullptr);
    env->DeleteLocalRef(selectionArgs);
    androidSafClearException(env);

    QString relativePath;
    if (cursor.isValid() && cursor.callMethod<jboolean>("moveToFirst")) {
        jint col = cursor.callMethod<jint>("getColumnIndex", "(Ljava/lang/String;)I",
                                           QJniObject::fromString("relative_path").object<jstring>());
        if (col >= 0) {
            relativePath = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", col).toString();
        }
    }
    if (cursor.isValid()) {
        cursor.callMethod<void>("close");
    }
    androidSafClearException(env);
    return relativePath;
}

//! Open a shared-storage folder in the system Files app (DocumentsUI).
//! ACTION_VIEW on a local file:// path pops up a chooser on Android that only
//! lists third-party file managers; a directory URI of the external storage
//! provider opens the built-in file browser directly on that folder.
static bool androidOpenSafFolder(const QString& relativePath)
{
    QString rel = relativePath;
    while (rel.endsWith('/')) {
        rel.chop(1);
    }
    const QString documentId = "primary:" + rel;

    QJniEnvironment env;
    QJniObject uri = QJniObject::callStaticObjectMethod(
        "android/provider/DocumentsContract", "buildDocumentUri",
        "(Ljava/lang/String;Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString("com.android.externalstorage.documents").object<jstring>(),
        QJniObject::fromString(documentId).object<jstring>());
    if (!uri.isValid() || !androidSafClearException(env, true)) {
        return false;
    }

    QJniObject intent("android/content/Intent");
    intent.callObjectMethod("setAction", "(Ljava/lang/String;)Landroid/content/Intent;",
                            QJniObject::fromString("android.intent.action.VIEW").object<jstring>());
    intent.callObjectMethod("setDataAndType", "(Landroid/net/Uri;Ljava/lang/String;)Landroid/content/Intent;",
                            uri.object<jobject>(),
                            QJniObject::fromString("vnd.android.document/directory").object<jstring>());
    intent.callObjectMethod("addFlags", "(I)Landroid/content/Intent;", jint(0x10000000)); // FLAG_ACTIVITY_NEW_TASK

    QJniObject context = QNativeInterface::QAndroidApplication::context();
    // startActivity returns void; callObjectMethod would trip CheckJNI for a
    // return-type mismatch and abort the process.
    context.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object<jobject>());
    if (!androidSafClearException(env, true)) {
        return false;
    }
    return true;
}

//! Some OEM MediaStore providers reject renaming SAF documents ("Rename not
//! supported") and may mangle the extension (.wav -> .wave), so create a
//! properly named document in shared storage instead.
static QString androidSafCreateDocument(const QString& displayName, const QString& relativePath)
{
    QJniEnvironment env;
    QJniObject resolver = androidSafResolver();
    QJniObject collection = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;", QJniObject::fromString("external").object<jstring>());
    if (!resolver.isValid() || !collection.isValid()) {
        return QString();
    }

    QString dir = relativePath.isEmpty() ? QStringLiteral("Documents/MuseScore/") : relativePath;
    if (!dir.endsWith('/')) {
        dir += '/';
    }

    QJniObject values("android/content/ContentValues");
    values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/String;)V",
                            QJniObject::fromString("_display_name").object<jstring>(),
                            QJniObject::fromString(displayName).object<jstring>());
    values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/String;)V",
                            QJniObject::fromString("relative_path").object<jstring>(),
                            QJniObject::fromString(dir).object<jstring>());
    values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/String;)V",
                            QJniObject::fromString("mime_type").object<jstring>(),
                            QJniObject::fromString("application/octet-stream").object<jstring>());

    QJniObject uri = resolver.callObjectMethod("insert", "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;",
                                               collection.object<jobject>(), values.object<jobject>());
    androidSafClearException(env);
    if (!uri.isValid()) {
        LOGE() << "ANDROID SAF MediaStore insert failed:" << displayName << dir;
        return QString();
    }
    return uri.callMethod<QString>("toString");
}

static QString androidMediaStoreFilePath(const QString& uriStr);

static void androidSafDeletePlaceholder(const QString& uriStr)
{
    if (uriStr.isEmpty()) {
        return;
    }
    QJniEnvironment env;
    QJniObject uri = androidSafUri(uriStr);
    QJniObject resolver = androidSafResolver();
    // MediaStore-backed rows (created by androidSafCreateDocument, or documents
    // handed back by the MediaProvider documents UI) must be deleted through
    // MediaStore; also drop the underlying file if all-files access is granted.
    const QString mediaId = androidMediaStoreIdFromUri(uriStr);
    if (uriStr.startsWith("content://media/") || !mediaId.isEmpty()) {
        QJniObject mediaUri = androidSafUri("content://media/external/file/" + mediaId);
        resolver.callMethod<jint>("delete", "(Landroid/net/Uri;Ljava/lang/String;[Ljava/lang/String;)I",
                                  mediaUri.object<jobject>(), nullptr, nullptr);
        androidSafClearException(env);
        const QString direct = androidMediaStoreFilePath(uriStr);
        if (!direct.isEmpty() && QFile::exists(direct)) {
            QFile::remove(direct);
        }
        return;
    }
    QJniObject::callStaticMethod<jboolean>("android/provider/DocumentsContract", "deleteDocument",
                                           "(Landroid/content/ContentResolver;Landroid/net/Uri;)Z",
                                           resolver.object<jobject>(), uri.object<jobject>());
    androidSafClearException(env);
}

static bool androidSafCopyToFile(const QString& uriStr, const QString& localPath)
{
    QJniEnvironment env;
    QJniObject uri = androidSafUri(uriStr);
    QJniObject resolver = androidSafResolver();
    QJniObject in = resolver.callObjectMethod("openInputStream", "(Landroid/net/Uri;)Ljava/io/InputStream;",
                                              uri.object<jobject>());
    androidSafClearException(env);
    if (!in.isValid()) {
        LOGE() << "ANDROID SAF openInputStream failed:" << uriStr;
        return false;
    }

    QFile out(localPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        LOGE() << "ANDROID SAF staging write failed:" << localPath;
        in.callMethod<void>("close");
        return false;
    }

    constexpr jsize chunkSize = 64 * 1024;
    jbyteArray buf = env->NewByteArray(chunkSize);
    bool ok = buf != nullptr;
    if (!ok) {
        androidSafClearException(env);
    }
    while (ok) {
        const jint n = in.callMethod<jint>("read", "([B)I", buf);
        if (env->ExceptionCheck()) {
            ok = false;
            break;
        }
        if (n <= 0) {
            // -1 is normal EOF for InputStream.read(); keep ok=true here.
            break;
        }
        QByteArray data;
        data.resize(n);
        env->GetByteArrayRegion(buf, 0, n, reinterpret_cast<jbyte*>(data.data()));
        if (out.write(data) != data.size()) {
            ok = false;
            break;
        }
    }
    if (env->ExceptionCheck()) {
        ok = false;
    }
    androidSafClearException(env);
    if (buf) {
        env->DeleteLocalRef(buf);
    }
    in.callMethod<void>("close");
    androidSafClearException(env);
    out.close();
    if (!ok) {
        LOGE() << "ANDROID SAF read failed:" << uriStr;
        QFile::remove(localPath);
    }
    return ok;
}

static bool androidSafCopyFromLocalFile(const QString& uriStr, const QString& localPath)
{
    QFile in(localPath);
    if (!in.open(QIODevice::ReadOnly)) {
        LOGE() << "ANDROID SAF staging read failed:" << localPath;
        return false;
    }

    QJniEnvironment env;
    QJniObject uri = androidSafUri(uriStr);
    QJniObject resolver = androidSafResolver();
    QJniObject out = resolver.callObjectMethod(
        "openOutputStream", "(Landroid/net/Uri;Ljava/lang/String;)Ljava/io/OutputStream;",
        uri.object<jobject>(), QJniObject::fromString("wt").object<jstring>());
    androidSafClearException(env);
    if (!out.isValid()) {
        LOGE() << "ANDROID SAF openOutputStream failed:" << uriStr;
        in.close();
        return false;
    }

    bool ok = true;
    while (!in.atEnd()) {
        QByteArray data = in.read(64 * 1024);
        if (data.isEmpty()) {
            if (in.error() != QFileDevice::NoError) {
                ok = false;
            }
            break;
        }
        jbyteArray buf = env->NewByteArray(data.size());
        if (!buf) {
            ok = false;
            break;
        }
        env->SetByteArrayRegion(buf, 0, data.size(), reinterpret_cast<const jbyte*>(data.constData()));
        out.callMethod<void>("write", "([B)V", buf);
        env->DeleteLocalRef(buf);
        if (env->ExceptionCheck()) {
            ok = false;
            break;
        }
    }
    if (env->ExceptionCheck()) {
        ok = false;
    }
    if (ok) {
        out.callMethod<void>("flush");
        if (env->ExceptionCheck()) {
            ok = false;
        }
    }
    androidSafClearException(env);
    out.callMethod<void>("close");
    if (env->ExceptionCheck()) {
        ok = false;
    }
    androidSafClearException(env);
    if (!ok) {
        LOGE() << "ANDROID SAF write failed:" << uriStr;
    }
    return ok;
}

static QString androidSafFirstFilterSuffix(const std::vector<std::string>& filter)
{
    static const QRegularExpression re("\\(\\*\\.([A-Za-z0-9]+)\\)");
    for (const std::string& f : filter) {
        QRegularExpressionMatch m = re.match(QString::fromStdString(f));
        if (m.hasMatch()) {
            return "." + m.captured(1);
        }
    }
    return QString();
}

static QString androidSanitizeFileName(const QString& name)
{
    QString result = name;
    result.replace('/', '_');
    result.replace('\\', '_');
    result.replace(':', '_');
    return result;
}

//! Resolve a shared-storage filename to a MediaStore item URI owned/readable
//! by this app (ExternalStorageProvider SAF grants are not given by ColorOS).
static QString androidSafMediaStoreUriForName(const QString& displayName, const QString& relativeDir)
{
    if (displayName.isEmpty()) {
        return QString();
    }

    QJniEnvironment env;
    QJniObject resolver = androidSafResolver();
    QJniObject collection = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;", QJniObject::fromString("external").object<jstring>());
    if (!resolver.isValid() || !collection.isValid()) {
        return QString();
    }

    QJniObject nameArg = QJniObject::fromString(displayName);
    const bool filterDir = !relativeDir.isEmpty();
    jobjectArray selectionArgs = env->NewObjectArray(filterDir ? 2 : 1, env->FindClass("java/lang/String"), nullptr);
    env->SetObjectArrayElement(selectionArgs, 0, nameArg.object<jstring>());
    QJniObject dirArg;
    if (filterDir) {
        dirArg = QJniObject::fromString(relativeDir);
        env->SetObjectArrayElement(selectionArgs, 1, dirArg.object<jstring>());
    }

    const QJniObject selection = QJniObject::fromString(filterDir
                                                       ? QStringLiteral("_display_name=? AND relative_path=?")
                                                       : QStringLiteral("_display_name=?"));
    QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
        collection.object<jobject>(), nullptr,
        selection.object<jstring>(), selectionArgs, nullptr);
    env->DeleteLocalRef(selectionArgs);
    androidSafClearException(env);

    QString result;
    if (cursor.isValid() && cursor.callMethod<jboolean>("moveToFirst")) {
        jint col = cursor.callMethod<jint>("getColumnIndex", "(Ljava/lang/String;)I",
                                           QJniObject::fromString("_id").object<jstring>());
        if (col >= 0) {
            result = QString("content://media/external/file/%1")
                     .arg(cursor.callMethod<jlong>("getLong", "(I)J", col));
        }
    }
    if (cursor.isValid()) {
        cursor.callMethod<void>("close");
    }
    androidSafClearException(env);
    return result;
}

static QString androidExternalStoragePath(const QString& uriStr)
{
    static const QString prefix = "content://com.android.externalstorage.documents/document/";
    if (!uriStr.startsWith(prefix)) {
        return QString();
    }

    const QString decoded = QUrl::fromPercentEncoding(uriStr.mid(prefix.length()).toUtf8());
    const int colon = decoded.indexOf(':');
    if (colon < 0 || decoded.left(colon).compare("primary", Qt::CaseInsensitive) != 0) {
        return QString();
    }
    const QString root = QStringLiteral("/storage/emulated/0");
    const QString relative = QDir::cleanPath(decoded.mid(colon + 1));
    if (relative.isEmpty() || relative == "." || relative.startsWith("../") || relative == ".."
        || relative.startsWith('/')) {
        return QString();
    }
    const QString full = QDir::cleanPath(root + "/" + relative);
    if (!full.startsWith(root + "/")) {
        return QString();
    }
    return full;
}

static QString androidPublicDownloadsPath()
{
    QString path;
    QJniObject dir = QJniObject::callStaticObjectMethod(
        "android/os/Environment", "getExternalStoragePublicDirectory",
        "(Ljava/lang/String;)Ljava/io/File;",
        QJniObject::fromString("Download").object<jstring>());
    if (dir.isValid()) {
        path = dir.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;").toString();
    }
    if (path.isEmpty()) {
        path = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    }
    return path;
}

static int androidSdkInt()
{
    return QJniObject::getStaticField<jint>("android/os/Build$VERSION", "SDK_INT");
}

static bool androidIsAllFilesAccessGranted()
{
    // Ask the activity so the check is valid on every supported API level:
    // Android 11+ uses Environment.isExternalStorageManager(), Android 8-10
    // checks the READ/WRITE_EXTERNAL_STORAGE runtime permissions instead.
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        return false;
    }
    const jboolean granted = context.callMethod<jboolean>("isStorageAccessGranted", "()Z");
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return granted;
}

//! Score files are non-media and cannot be read through READ_EXTERNAL_STORAGE on
//! Android 11+; all-files access is the desktop-style way to open/save anywhere.
static void androidRequestAllFilesAccess()
{
    QJniEnvironment env;
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        LOGE() << "ANDROID could not open all-files access settings: no context";
        return;
    }
    context.callMethod<void>("openAllFilesAccessSettings", "()V");
    androidSafClearException(env);
    LOGI() << "ANDROID requested all-files access settings";
}

//! Build the shared-storage path for a MediaStore-backed document URI
//! (content://media/external/file/<id> or a MediaProvider documents URI)
//! without needing SAF grants.
static QString androidMediaStoreFilePath(const QString& uriStr)
{
    const QString docId = androidMediaStoreIdFromUri(uriStr);
    if (docId.isEmpty()) {
        return QString();
    }

    QJniEnvironment env;
    QJniObject resolver = androidSafResolver();
    QJniObject collection = QJniObject::callStaticObjectMethod(
        "android/provider/MediaStore$Files", "getContentUri",
        "(Ljava/lang/String;)Landroid/net/Uri;", QJniObject::fromString("external").object<jstring>());
    if (!resolver.isValid() || !collection.isValid()) {
        return QString();
    }

    QJniObject idArg = QJniObject::fromString(docId);
    jobjectArray selectionArgs = env->NewObjectArray(1, env->FindClass("java/lang/String"), nullptr);
    env->SetObjectArrayElement(selectionArgs, 0, idArg.object<jstring>());
    QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
        collection.object<jobject>(), nullptr,
        QJniObject::fromString("_id=?").object<jstring>(), selectionArgs, nullptr);
    env->DeleteLocalRef(selectionArgs);
    androidSafClearException(env);

    QString relativePath;
    QString displayName;
    if (cursor.isValid() && cursor.callMethod<jboolean>("moveToFirst")) {
        jint relCol = cursor.callMethod<jint>("getColumnIndex", "(Ljava/lang/String;)I",
                                              QJniObject::fromString("relative_path").object<jstring>());
        if (relCol >= 0) {
            relativePath = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", relCol).toString();
        }
        jint nameCol = cursor.callMethod<jint>("getColumnIndex", "(Ljava/lang/String;)I",
                                               QJniObject::fromString("_display_name").object<jstring>());
        if (nameCol >= 0) {
            displayName = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", nameCol).toString();
        }
    }
    if (cursor.isValid()) {
        cursor.callMethod<void>("close");
    }
    androidSafClearException(env);

    if (displayName.isEmpty()) {
        return QString();
    }
    QString rel = relativePath;
    if (rel.startsWith('/')) {
        rel.remove(0, 1);
    }
    if (!rel.isEmpty() && !rel.endsWith('/')) {
        rel += '/';
    }
    return "/storage/emulated/0/" + rel + displayName;
}

//! Overwrite a shared-storage file directly (all-files access is granted).
static bool androidWriteLocalFile(const QString& stagingPath, const QString& destPath)
{
    QFile in(stagingPath);
    if (!in.open(QIODevice::ReadOnly)) {
        return false;
    }
    // QSaveFile writes to a sibling temp file and changes the destination in
    // one atomic step only after the bytes are safely on disk.
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    bool ok = true;
    while (!in.atEnd()) {
        const QByteArray data = in.read(64 * 1024);
        if (data.isEmpty()) {
            if (in.error() != QFileDevice::NoError) {
                ok = false;
            }
            break;
        }
        if (out.write(data) != data.size()) {
            ok = false;
            break;
        }
    }
    in.close();
    if (ok) {
        ok = out.commit();
    } else {
        out.cancelWriting();
    }
    return ok;
}

static QString androidMediaStoreFilePath(const QString& uriStr);

static io::path_t androidStageOpenedUri(const QString& value, const std::vector<std::string>& filter)
{
    if (!value.startsWith("content://")) {
        return io::path_t(QUrl::fromUserInput(value).toLocalFile());
    }

    const QString externalPath = androidExternalStoragePath(value);

    // With all-files access the shared-storage file can be used in place:
    // saves write straight back to it, recents keep a real path, and nothing
    // goes stale in app-private storage.
    QString directPath = externalPath;
    if (directPath.isEmpty()) {
        directPath = androidMediaStoreFilePath(value);
    }
    if (!directPath.isEmpty() && QFileInfo(directPath).isReadable()) {
        LOGI() << "ANDROID opening shared-storage file directly:" << directPath;
        return io::path_t(directPath);
    }
    QString name = androidSanitizeFileName(androidSafDisplayName(value));
    if (name.isEmpty() && !externalPath.isEmpty()) {
        name = androidSanitizeFileName(QFileInfo(externalPath).fileName());
    }

    const QString suffix = androidSafFirstFilterSuffix(filter);
    if (name.isEmpty()) {
        name = QString("score_%1%2").arg(++s_safOpenSeq).arg(suffix.isEmpty() ? ".mscz" : suffix);
    } else if (name.endsWith(".bin", Qt::CaseInsensitive)) {
        // DocumentsUI appends .bin for MIME types it does not know. Strip the
        // synthetic suffix and keep the real extension when one is present
        // (e.g. foo.musicxml.bin -> foo.musicxml); only fall back to the filter
        // suffix when there is no usable extension left.
        name.chop(4);
        if (name.isEmpty()) {
            name = QString("score_%1%2").arg(++s_safOpenSeq).arg(suffix.isEmpty() ? ".mscz" : suffix);
        } else if (!suffix.isEmpty() && !name.contains('.')) {
            name += suffix;
        }
    } else if (!suffix.isEmpty() && !name.contains('.')) {
        name += suffix;
    }

    QDir().mkpath(SAF_OPEN_DIR);
    // Keep the original display name: the staged filename becomes the project
    // name in the UI and leaks into exported file names. Disambiguate only on
    // a collision, otherwise opening a second same-named file would overwrite
    // the copy backing an already open project.
    QString path = SAF_OPEN_DIR + "/" + name;
    {
        const QFileInfo nameInfo(name);
        const QString stem = nameInfo.completeBaseName();
        const QString ext = nameInfo.suffix();
        int dupCounter = 1;
        while (QFile::exists(path)) {
            const QString dupName = ext.isEmpty()
                                    ? QString("%1 (%2)").arg(stem).arg(dupCounter)
                                    : QString("%1 (%2).%3").arg(stem).arg(dupCounter).arg(ext);
            path = SAF_OPEN_DIR + "/" + dupName;
            ++dupCounter;
        }
    }
    // ColorOS's SAF picker returns ExternalStorageProvider URIs without granting
    // this app read permission (openInputStream fails). Shared-storage paths are
    // directly readable by the app, so prefer the real file, then fall back to
    // the MediaStore item with the same filename, then the (granted) SAF stream.
    bool ok = false;
    if (!externalPath.isEmpty()) {
        ok = QFileInfo(externalPath).isReadable() && QFile::copy(externalPath, path);
        if (!ok) {
            QString relDir;
            const QString rootPrefix = "/storage/emulated/0/";
            if (externalPath.startsWith(rootPrefix)) {
                const QString rel = externalPath.mid(rootPrefix.size());
                const int slash = rel.lastIndexOf('/');
                relDir = slash >= 0 ? rel.left(slash + 1) : QString();
            }
            const QString mediaUri = androidSafMediaStoreUriForName(QFileInfo(externalPath).fileName(), relDir);
            if (!mediaUri.isEmpty()) {
                ok = androidSafCopyToFile(mediaUri, path);
            }
        }
    }
    if (!ok) {
        ok = androidSafCopyToFile(value, path);
    }
    if (!ok) {
        LOGE() << "ANDROID SAF staged open failed:" << value << externalPath;
        if (!androidIsAllFilesAccessGranted()) {
            androidRequestAllFilesAccess();
        }
        return io::path_t();
    }

    // Remember where the staged copy came from: saving the opened project writes
    // the edited bytes back to the user's document, and reveal-in-folder works.
    SafSaveTarget openedTarget;
    openedTarget.uri = value;
    s_safSaveTargets.insert(path, openedTarget);

    return io::path_t(path);
}

static io::path_t androidStageSaveUri(const QString& value, const io::path_t& defaultPath,
                                      const std::vector<std::string>& filter)
{
    if (!value.startsWith("content://")) {
        return io::path_t(QUrl::fromUserInput(value).toLocalFile());
    }

    QString suggested = androidSanitizeFileName(io::filename(defaultPath).toQString());
    const QString suffix = androidSafFirstFilterSuffix(filter);
    if (suggested.isEmpty()) {
        suggested = "Untitled" + (suffix.isEmpty() ? ".mscz" : suffix);
    } else if (!suffix.isEmpty() && !suggested.endsWith(suffix, Qt::CaseInsensitive)) {
        suggested += suffix;
    }

    QString name = androidSanitizeFileName(androidSafDisplayName(value));
    const QString userSuffix = name.mid(name.lastIndexOf('.'));
    const bool suffixAllowed = !suffix.isEmpty() && userSuffix.compare(suffix, Qt::CaseInsensitive) == 0;

    SafSaveTarget target;
    target.uri = value;
    if (name.isEmpty() || name.endsWith(".bin", Qt::CaseInsensitive) || !suffixAllowed) {
        // DocumentsUI appends .bin because the MIME type of .mscz is unknown.
        // Create a properly named document in shared storage instead.
        QString created = androidSafCreateDocument(suggested, androidSafRelativePathForUri(value));
        if (created.isEmpty()) {
            LOGE() << "ANDROID SAF failed to create target document:" << suggested;
            return io::path_t();
        }
        target.placeholderUri = value;
        target.uri = created;
        name = suggested;
    }

    // When all-files access is granted, write directly to the real shared-storage
    // file. This keeps the project path human-readable (project properties,
    // recents, autosave) and avoids copying the file twice on every save.
    if (androidIsAllFilesAccessGranted()) {
        QString directPath = androidMediaStoreFilePath(target.uri);
        if (directPath.isEmpty()) {
            directPath = androidExternalStoragePath(target.uri);
        }
        if (!directPath.isEmpty()) {
            QFileInfo info(directPath);
            if (info.absoluteDir().exists() && QFileInfo(info.absolutePath()).isWritable()) {
                LOGI() << "ANDROID saving directly to shared storage:" << directPath;
                if (!target.placeholderUri.isEmpty() && target.placeholderUri != target.uri) {
                    androidSafDeletePlaceholder(target.placeholderUri);
                }
                return io::path_t(directPath);
            }
        }
    }

    QDir().mkpath(SAF_STAGING_DIR);
    QString path = SAF_STAGING_DIR + "/" + name;
    {
        const QFileInfo nameInfo(name);
        const QString stem = nameInfo.completeBaseName();
        const QString ext = nameInfo.suffix();
        int dupCounter = 1;
        while (QFile::exists(path) || s_safSaveTargets.contains(path)) {
            const QString dupName = ext.isEmpty()
                                    ? QString("%1 (%2)").arg(stem).arg(dupCounter)
                                    : QString("%1 (%2).%3").arg(stem).arg(dupCounter).arg(ext);
            path = SAF_STAGING_DIR + "/" + dupName;
            ++dupCounter;
        }
    }

    s_safSaveTargets.insert(path, target);
    return io::path_t(path);
}
#endif

IInteractive::ButtonData Interactive::buttonData(Button b) const
{
    constexpr bool accent = true;

    switch (b) {
    case IInteractive::Button::NoButton:    return ButtonData(int(b), "");
    case IInteractive::Button::Ok:          return ButtonData(int(b), muse::trc("global", "OK"), accent);
    case IInteractive::Button::Save:        return ButtonData(int(b), muse::trc("global", "Save"), accent);
    case IInteractive::Button::SaveAll:     return ButtonData(int(b), muse::trc("global", "Save all"));
    case IInteractive::Button::DontSave:    return ButtonData(int(b), muse::trc("global", "Don’t save"));
    case IInteractive::Button::Open:        return ButtonData(int(b), muse::trc("global", "Open"));
    case IInteractive::Button::Yes:         return ButtonData(int(b), muse::trc("global", "Yes"), accent);
    case IInteractive::Button::YesToAll:    return ButtonData(int(b), muse::trc("global", "Yes to all"), accent);
    case IInteractive::Button::No:          return ButtonData(int(b), muse::trc("global", "No"));
    case IInteractive::Button::NoToAll:     return ButtonData(int(b), muse::trc("global", "No to all"));
    case IInteractive::Button::Abort:       return ButtonData(int(b), muse::trc("global", "Abort"));
    case IInteractive::Button::Retry:       return ButtonData(int(b), muse::trc("global", "Retry"));
    case IInteractive::Button::Ignore:      return ButtonData(int(b), muse::trc("global", "Ignore"));
    case IInteractive::Button::Close:       return ButtonData(int(b), muse::trc("global", "Close"));
    case IInteractive::Button::Cancel:      return ButtonData(int(b), muse::trc("global", "Cancel"));
    case IInteractive::Button::Discard:     return ButtonData(int(b), muse::trc("global", "Discard"));
    case IInteractive::Button::Help:        return ButtonData(int(b), muse::trc("global", "Help"));
    case IInteractive::Button::Apply:       return ButtonData(int(b), muse::trc("global", "Apply"));
    case IInteractive::Button::Reset:       return ButtonData(int(b), muse::trc("global", "Reset"));
    case IInteractive::Button::Continue:    return ButtonData(int(b), muse::trc("global", "Continue"));
    case IInteractive::Button::Next:
    case IInteractive::Button::Back:
    case IInteractive::Button::Select:
    case IInteractive::Button::Clear:
    case IInteractive::Button::Done:
    case IInteractive::Button::RestoreDefaults:
    case IInteractive::Button::CustomButton: break;
    }

    return ButtonData(int(b), "");
}

UriQuery Interactive::makeQuery(const std::string& type, const std::string& contentTitle,
                                const Text& text,
                                const ButtonDatas& buttons, int defBtn,
                                const Options& options, const std::string& dialogTitle) const
{
    auto format = [](IInteractive::TextFormat f) {
        switch (f) {
        case IInteractive::TextFormat::Auto:      return Qt::AutoText;
        case IInteractive::TextFormat::PlainText: return Qt::PlainText;
        case IInteractive::TextFormat::RichText:  return Qt::RichText;
        }
        return Qt::PlainText;
    };

    UriQuery q("muse://interactive/standard");
    q.set("type", type)
    .set("contentTitle", contentTitle)
    .set("text", text.text)
    .set("textFormat", (int)format(text.format))
    .set("detailedText", text.detailedText)
    .set("defaultButtonId", defBtn)
    .set("withIcon", options.testFlag(IInteractive::Option::WithIcon))
    .set("withDontShowAgainCheckBox", options.testFlag(IInteractive::Option::WithDontShowAgainCheckBox))
    .set("dialogTitle", dialogTitle);

    ValList buttonsList;
    ValList customButtonsList;
    if (buttons.empty()) {
        buttonsList.push_back(Val(static_cast<int>(IInteractive::Button::Ok)));
    } else {
        for (const IInteractive::ButtonData& buttonData: buttons) {
            ValMap customButton;
            customButton["text"] = Val(buttonData.text);
            customButton["buttonId"] = Val(buttonData.btn);
            customButton["role"] = Val(static_cast<int>(buttonData.role));
            customButton["isAccent"] = Val(buttonData.accent);
            customButton["isLeftSide"] = Val(buttonData.leftSide);
            customButton["icon"] = Val(buttonData.icon);
            customButtonsList.push_back(Val(customButton));
        }
    }

    q.set("buttons", Val(buttonsList))
    .set("customButtons", Val(customButtonsList));

    return q;
}

IInteractive::Result Interactive::makeResult(const Val& val) const
{
    QVariantMap resultMap = val.toQVariant().toMap();
    int btn = resultMap["buttonId"].toInt();
    bool showAgain = resultMap["showAgain"].toBool();
    return IInteractive::Result(btn, showAgain);
}

async::Promise<IInteractive::Result> Interactive::openStandardAsync(const std::string& type, const std::string& contentTitle,
                                                                    const Text& text,
                                                                    const ButtonDatas& buttons, int defBtn,
                                                                    const Options& options, const std::string& dialogTitle)
{
    UriQuery q = makeQuery(type, contentTitle, text, buttons, defBtn, options, dialogTitle);

    return provider()->openAsync(q)
           .then<IInteractive::Result>(
        this,
        [this](const Val& val, auto resolve, auto /*reject*/) {
        return resolve(makeResult(val));
    },
        [](int code, const std::string& msg, auto resolve, auto reject) {
        //! NOTE To simplify writing the handlers
        (void)resolve(IInteractive::Result((int)IInteractive::Button::Cancel));
        return reject(code, msg);
    });
}

IInteractive::Result Interactive::openStandardSync(const std::string& type, const std::string& contentTitle,
                                                   const Text& text,
                                                   const ButtonDatas& buttons, int defBtn,
                                                   const Options& options, const std::string& dialogTitle)
{
    UriQuery q = makeQuery(type, contentTitle, text, buttons, defBtn, options, dialogTitle);
    RetVal<Val> rv = provider()->openSync(q);

    if (rv.ret) {
        return makeResult(rv.val);
    } else {
        return IInteractive::Result((int)IInteractive::Button::Cancel);
    }
}

IInteractive::Result Interactive::questionSync(const std::string& contentTitle, const Text& text,
                                               const ButtonDatas& buttons, int defBtn,
                                               const Options& options, const std::string& dialogTitle)
{
    return openStandardSync("QUESTION", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

async::Promise<IInteractive::Result> Interactive::question(const std::string& contentTitle, const Text& text,
                                                           const ButtonDatas& buttons, int defBtn,
                                                           const Options& options, const std::string& dialogTitle)
{
    return openStandardAsync("QUESTION", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

IInteractive::Result Interactive::infoSync(const std::string& contentTitle, const Text& text,
                                           const ButtonDatas& buttons, int defBtn,
                                           const Options& options, const std::string& dialogTitle)
{
    return openStandardSync("INFO", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

async::Promise<IInteractive::Result> Interactive::info(const std::string& contentTitle, const Text& text,
                                                       const ButtonDatas& buttons, int defBtn,
                                                       const Options& options, const std::string& dialogTitle)
{
    return openStandardAsync("INFO", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

IInteractive::Result Interactive::warningSync(const std::string& contentTitle, const Text& text,
                                              const ButtonDatas& buttons, int defBtn,
                                              const Options& options, const std::string& dialogTitle)
{
    return openStandardSync("WARNING", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

async::Promise<IInteractive::Result> Interactive::warning(const std::string& contentTitle, const Text& text,
                                                          const ButtonDatas& buttons, int defBtn,
                                                          const Options& options, const std::string& dialogTitle)
{
    return openStandardAsync("WARNING", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

IInteractive::Result Interactive::errorSync(const std::string& contentTitle, const Text& text,
                                            const ButtonDatas& buttons, int defBtn,
                                            const Options& options, const std::string& dialogTitle)
{
    return openStandardSync("ERROR", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

async::Promise<IInteractive::Result> Interactive::error(const std::string& contentTitle, const Text& text,
                                                        const ButtonDatas& buttons, int defBtn,
                                                        const Options& options, const std::string& dialogTitle)
{
    return openStandardAsync("ERROR", contentTitle, text, buttons, defBtn, options, dialogTitle);
}

void Interactive::showProgress(const std::string& title, Progress progress)
{
    Uri uri("muse://interactive/progress");
    QVariantMap params;
    params["title"] = QString::fromStdString(title);
    params["progress"] = QVariant::fromValue(progress);

    provider()->openAsync(uri, params);
}

#ifdef Q_OS_LINUX
// see QQuickLabsPlatformFileDialog::FileMode
enum class FileDialogMode {
    OpenFile = 0,
    OpenFiles = 1,
    SaveFile = 2
};

static UriQuery makeSelectFileQuery(FileDialogMode mode, const std::string& title, const io::path_t& current,
                                    const std::vector<std::string>& filter, const int options = 0)
{
    UriQuery q("muse://interactive/selectfile");
    q.set("title", title);

    ValList filterList;
    for (const std::string& f : filter) {
        filterList.push_back(Val(f));
    }

    q.set("nameFilters", filterList);
    q.set("fileMode", static_cast<int>(mode));
    q.set("options", options);
    if (mode == FileDialogMode::OpenFile || mode == FileDialogMode::OpenFiles) {
        q.set("selectExisting", true);
        q.set("folder", QUrl::fromLocalFile(current.toQString()).toString().toStdString());
    } else if (mode == FileDialogMode::SaveFile) {
        q.set("currentFile", QUrl::fromLocalFile(current.toQString()).toString().toStdString());
    }

    return q;
}

#endif

#ifndef Q_OS_LINUX
static QString filterToString(const std::vector<std::string>& filter)
{
    QStringList result;
    for (const std::string& nameFilter : filter) {
        result << QString::fromStdString(nameFilter);
    }

    return result.join(";;");
}

#endif

async::Promise<io::path_t> Interactive::selectOpeningFile(const std::string& title, const io::path_t& dir,
                                                          const std::vector<std::string>& filter)
{
#ifdef Q_OS_ANDROID
    // NOTE: with AsyncByBody the body runs in the constructor, i.e. before the
    // caller attaches onResolve. Resolving synchronously would be dropped
    // (resolveCh has no receiver yet), and async::Async::call(this, ...) for
    // this object was not delivered either; a zero-timer is guaranteed to run
    // on the main thread after the caller had a chance to attach.
    UriQuery q = makeSelectFileQuery(FileDialogMode::OpenFile, title, dir, filter);
    return async::make_promise<io::path_t>([this, q, filter](auto resolve, auto reject) {
        RetVal<Val> rv = provider()->openSync(q);
        if (!rv.ret) {
            QTimer::singleShot(0, [reject, code = rv.ret.code(), text = rv.ret.text()]() {
                (void)reject(code, text);
            });
            return async::Promise<io::path_t>::Result::unchecked();
        }
        io::path_t path = androidStageOpenedUri(rv.val.toQString(), filter);
        LOGI() << "ANDROID staged open:" << path.toQString();
        if (path.empty()) {
            Ret ret = muse::make_ret(Ret::Code::UnknownError);
            QTimer::singleShot(0, [reject, code = ret.code(), text = ret.text()]() {
                (void)reject(code, text);
            });
            return async::Promise<io::path_t>::Result::unchecked();
        }
        QTimer::singleShot(0, [resolve, path]() {
            (void)resolve(path);
        });
        return async::Promise<io::path_t>::Result::unchecked();
    }, async::PromiseType::AsyncByBody);
#else
#ifndef Q_OS_LINUX
    return async::make_promise<io::path_t>([title, dir, filter](auto resolve, auto reject) {
        QFileDialog* dlg = new QFileDialog(nullptr, QString::fromStdString(title), dir.toQString(), filterToString(filter));

        dlg->setFileMode(QFileDialog::ExistingFile);

        QObject::connect(dlg, &QFileDialog::finished, [dlg, resolve, reject](int result) {
            dlg->deleteLater();

            QStringList files = dlg->selectedFiles();

            if (result != QDialog::Accepted || files.isEmpty()) {
                Ret ret = muse::make_ret(Ret::Code::Cancel);
                (void)reject(ret.code(), ret.text());
                return;
            }

            QString file = files.first();
            (void)resolve(file);
        });

        dlg->open();

        return async::Promise<io::path_t>::Result::unchecked();
    }, async::PromiseType::AsyncByBody);

#else

    UriQuery q = makeSelectFileQuery(FileDialogMode::OpenFile, title, dir, filter);

    async::Promise<Val> promise = provider()->openAsync(q);

    return async::make_promise<io::path_t>([promise, this, filter](auto resolve, auto reject) {
        async::Promise<Val> mut = promise;
        mut.onResolve(this, [resolve, filter](const Val& val) {
            (void)resolve(QUrl::fromUserInput(val.toQString()).toLocalFile());
        }).onReject(this, [resolve, reject](int code, const std::string& err) {
            (void)reject(code, err);
        });
        return async::Promise<io::path_t>::Result::unchecked();
    }, async::PromiseType::AsyncByBody);
#endif
#endif
}

io::path_t Interactive::selectOpeningFileSync(const std::string& title, const io::path_t& dir, const std::vector<std::string>& filter,
                                              const int options)
{
#ifndef Q_OS_LINUX
    const QFileDialog::Options qoptions = QFileDialog::Options::fromInt(options);
    QString result = QFileDialog::getOpenFileName(nullptr, QString::fromStdString(title), dir.toQString(), filterToString(
                                                      filter), nullptr, qoptions);
    return result;
#else
    UriQuery q = makeSelectFileQuery(FileDialogMode::OpenFile, title, dir, filter, options);

    RetVal<Val> rv = provider()->openSync(q);
    if (!rv.ret) {
        return io::path_t();
    }

#ifdef Q_OS_ANDROID
    return androidStageOpenedUri(rv.val.toQString(), filter);
#else
    return QUrl::fromUserInput(rv.val.toQString()).toLocalFile();
#endif
#endif
}

io::paths_t Interactive::selectOpeningFilesSync(const std::string& title, const io::path_t& dir, const std::vector<std::string>& filter,
                                                const int options)
{
#ifndef Q_OS_LINUX
    const QFileDialog::Options qoptions = QFileDialog::Options::fromInt(options);
    const QStringList result = QFileDialog::getOpenFileNames(nullptr, QString::fromStdString(title), dir.toQString(),
                                                             filterToString(filter), nullptr, qoptions);

    io::paths_t paths;
    paths.reserve(result.size());
    for (const QString& path : result) {
        paths.emplace_back(path);
    }

    return paths;
#else
    UriQuery q = makeSelectFileQuery(FileDialogMode::OpenFiles, title, dir, filter, options);

    RetVal<Val> rv = provider()->openSync(q);
    if (!rv.ret) {
        return io::paths_t();
    }

    ValList urls = rv.val.toList();

    io::paths_t paths;
    paths.reserve(urls.size());
    for (const Val& url : urls) {
#ifdef Q_OS_ANDROID
        paths.emplace_back(androidStageOpenedUri(url.toQString(), filter));
#else
        paths.emplace_back(QUrl::fromUserInput(url.toQString()).toLocalFile());
#endif
    }

    return paths;
#endif
}

io::path_t Interactive::selectSavingFileSync(const std::string& title, const io::path_t& dir, const std::vector<std::string>& filter,
                                             bool confirmOverwrite)
{
#ifdef Q_OS_ANDROID
    UNUSED(confirmOverwrite);
    // The ColorOS SAF save picker maps the MuseScore filter to
    // application/octet-stream and appends ".bin" to the filename. Save directly
    // into the public Downloads folder instead.
    const QString downloads = androidPublicDownloadsPath();
    QString defaultSuffix = androidSafFirstFilterSuffix(filter);
    if (defaultSuffix.isEmpty()) {
        defaultSuffix = QStringLiteral(".mscz");
    }

    const QString requested = dir.toQString();
    const QFileInfo requestedInfo(requested);
    const bool pathIsDirectory = requested.endsWith('/') || requested.endsWith('\\')
                                 || requestedInfo.isDir() || requestedInfo.suffix().isEmpty();
    QString name = pathIsDirectory ? QString() : androidSanitizeFileName(requestedInfo.fileName());
    if (name.isEmpty()) {
        // Several callers pass a folder (home path, styles folder) rather than a
        // file name; build a sensible default from the dialog title and filter.
        QString base = androidSanitizeFileName(QString::fromStdString(title).trimmed());
        base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
        if (base.isEmpty()) {
            base = QStringLiteral("Untitled");
        }
        name = base + defaultSuffix;
    }

    if (!androidIsAllFilesAccessGranted() && androidSdkInt() >= 29) {
        // Android 11+ without all-files access (and stock Android devices that
        // do not grant it): direct writes into /storage/emulated/0/Download
        // are rejected. MediaStore lets the app create its own document in
        // Downloads without any special permission; save into app-private
        // staging storage and copy it into that document afterwards.
        const QString suffix = QFileInfo(name).suffix();
        const QString stem = suffix.isEmpty() ? name : name.left(name.size() - suffix.length() - 1);
        QString candidateName = name;
        int counter = 1;
        while (!androidSafMediaStoreUriForName(candidateName, QStringLiteral("Download/")).isEmpty()) {
            candidateName = stem + QString(" (%1)").arg(counter) + (suffix.isEmpty() ? QString() : "." + suffix);
            ++counter;
        }
        const QString uri = androidSafCreateDocument(candidateName, QStringLiteral("Download/"));
        if (!uri.isEmpty()) {
            const io::path_t staged = androidStageSaveUri(uri, io::path_t(downloads + "/" + candidateName), filter);
            if (!staged.empty()) {
                LOGI() << "ANDROID saving file to Downloads via MediaStore:" << candidateName;
                return staged;
            }
        }
        LOGW() << "ANDROID MediaStore save target unavailable, trying direct path:" << candidateName;
    }

    if (!QDir().mkpath(downloads)) {
        LOGE() << "ANDROID failed to create public Downloads folder:" << downloads;
        return io::path_t();
    }
    QString candidate = downloads + "/" + name;
    const QString suffix = QFileInfo(name).suffix();
    const QString stem = suffix.isEmpty() ? name : name.left(name.size() - suffix.length() - 1);
    int counter = 1;
    while (QFileInfo::exists(candidate)) {
        candidate = downloads + "/" + stem + QString(" (%1)").arg(counter) + (suffix.isEmpty() ? QString() : "." + suffix);
        ++counter;
    }
    LOGI() << "ANDROID saving file to public Downloads:" << candidate;
    return io::path_t(candidate);
#else
#ifndef Q_OS_LINUX
    QFileDialog::Options options;
    options.setFlag(QFileDialog::DontConfirmOverwrite, !confirmOverwrite);
    QString result = QFileDialog::getSaveFileName(nullptr, QString::fromStdString(title), dir.toQString(), filterToString(
                                                      filter), nullptr, options);
    return result;
#else

    UriQuery q
        = makeSelectFileQuery(FileDialogMode::SaveFile, title, dir, filter, !confirmOverwrite ? QFileDialog::DontConfirmOverwrite : 0);

    RetVal<Val> rv = provider()->openSync(q);
    if (!rv.ret) {
        return io::path_t();
    }

    return QUrl::fromUserInput(rv.val.toQString()).toLocalFile();
#endif
#endif
}

#ifdef Q_OS_ANDROID
io::path_t Interactive::stageAndroidContentUri(const QString& uri) const
{
    static const std::vector<std::string> filter = { "MuseScore files (*.mscz)" };
    io::path_t path = androidStageOpenedUri(uri, filter);
    if (!path.empty()) {
        LOGI() << "ANDROID staged external content URI:" << uri << "->" << path.toQString();
    }
    return path;
}

bool Interactive::isAndroidSafStagedPath(const io::path_t& path) const
{
    return path.toQString().startsWith(SAF_STAGING_DIR + QStringLiteral("/"));
}

Ret Interactive::commitAndroidSafSave(const io::path_t& stagedFile) const
{
    const QString path = stagedFile.toQString();
    SafSaveTarget target = s_safSaveTargets.value(path);
    if (target.uri.isEmpty()) {
        return make_ok();
    }

    // Prefer writing straight to the shared-storage path when it can be resolved
    // (documents opened from / saved into Downloads, or MediaStore items): this
    // does not rely on OEM SAF grants and makes Save on an opened project really
    // update the original file.
    QString directPath = androidExternalStoragePath(target.uri);
    if (directPath.isEmpty()) {
        directPath = androidMediaStoreFilePath(target.uri);
    }
    bool written = false;
    if (!directPath.isEmpty() && androidIsAllFilesAccessGranted()) {
        written = androidWriteLocalFile(path, directPath);
        if (!written) {
            LOGW() << "ANDROID direct write failed, falling back to SAF stream:" << directPath;
        }
    }
    if (!written) {
        written = androidSafCopyFromLocalFile(target.uri, path);
    }
    if (!written) {
        return make_ret(Ret::Code::UnknownError);
    }

    androidSafDeletePlaceholder(target.placeholderUri);

    LOGI() << "ANDROID SAF committed:" << path << "->" << target.uri;
    return make_ok();
}

Ret Interactive::commitAndroidSafSaveMulti(const io::paths_t& stagedFiles, const io::path_t& baseStagedFile) const
{
    if (stagedFiles.empty()) {
        return make_ok();
    }

    const QString basePath = baseStagedFile.toQString();
    SafSaveTarget target = s_safSaveTargets.value(basePath);
    if (target.uri.isEmpty()) {
        // Not a SAF save: the caller already wrote right next to the destination.
        return make_ok();
    }

    // The folder is derived from the base document: MediaStore relative path
    // (e.g. "Download/OPPO 互联/") or the folder of an external-storage doc URI.
    QString folder = androidSafRelativePathForUri(target.uri);
    if (folder.isEmpty()) {
        const QString ext = androidExternalStoragePath(target.uri);
        static const QString prefix = "/storage/emulated/0/";
        if (ext.startsWith(prefix)) {
            const QString rel = ext.mid(prefix.size());
            const int slash = rel.lastIndexOf('/');
            folder = slash >= 0 ? rel.left(slash + 1) : QString();
        }
    }
    if (folder.isEmpty()) {
        LOGE() << "ANDROID cannot resolve destination folder for multi-file export:" << target.uri;
        return make_ret(Ret::Code::UnknownError);
    }
    if (!folder.endsWith('/')) {
        folder += '/';
    }

    // Remove the empty document(s) the picker created for the base file name.
    androidSafDeletePlaceholder(target.uri);
    androidSafDeletePlaceholder(target.placeholderUri);

    bool allOk = true;
    for (const io::path_t& staged : stagedFiles) {
        const QString stagedPath = staged.toQString();
        const QString displayName = QFileInfo(stagedPath).fileName();
        QString uri = androidSafCreateDocument(displayName, folder);
        bool ok = !uri.isEmpty() && androidSafCopyFromLocalFile(uri, stagedPath);
        if (!ok) {
            // Fallback: write directly when the folder maps to shared storage.
            if (!uri.isEmpty()) {
                androidSafDeletePlaceholder(uri);
            }
            const QString directPath = "/storage/emulated/0/" + folder + displayName;
            ok = androidIsAllFilesAccessGranted() && androidWriteLocalFile(stagedPath, directPath);
        }
        if (!ok) {
            LOGE() << "ANDROID multi-file export failed:" << displayName << folder;
            allOk = false;
            continue;
        }
        LOGI() << "ANDROID SAF exported:" << stagedPath << "->" << folder + displayName;
    }

    return allOk ? make_ok() : make_ret(Ret::Code::UnknownError);
}
#endif

io::path_t Interactive::selectDirectory(const std::string& title, const io::path_t& dir)
{
#ifndef Q_OS_LINUX
    QString result = QFileDialog::getExistingDirectory(nullptr, QString::fromStdString(title), dir.toQString());
    return result;
#else

    UriQuery q("muse://interactive/selectdir");
    q.set("title", title);
    q.set("folder", QUrl::fromLocalFile(dir.toQString()).toLocalFile().toStdString());

    RetVal<Val> rv = provider()->openSync(q);
    if (!rv.ret) {
        return io::path_t();
    }

#ifdef Q_OS_ANDROID
    // A content:// directory URI has no local filesystem path.
    if (rv.val.toQString().startsWith("content://")) {
        return io::path_t();
    }
#endif
    return QUrl::fromUserInput(rv.val.toQString()).toLocalFile();
#endif
}

io::paths_t Interactive::selectMultipleDirectories(const std::string& title, const io::path_t& dir, const io::paths_t& selectedDirectories)
{
    UriQuery q("muse://interactive/selectmultipledirectories");
    q.set("title", title)
    .set("selectedDirectories", io::pathsToString(selectedDirectories))
    .set("startDir", dir.toStdString());

    RetVal<Val> result = openSync(q);
    if (!result.ret) {
        return selectedDirectories;
    }

    return io::pathsFromString(result.val.toString());
}

async::Promise<Color> Interactive::selectColor(const Color& color, const std::string& title, bool allowAlpha)
{
    return provider()->selectColor(color, title, allowAlpha);
}

bool Interactive::isSelectColorOpened() const
{
    return provider()->isSelectColorOpened();
}

RetVal<Val> Interactive::openSync(const UriQuery& uri)
{
    return provider()->openSync(uri);
}

async::Promise<Val> Interactive::open(const UriQuery& uri)
{
    return provider()->openAsync(uri);
}

RetVal<bool> Interactive::isOpened(const UriQuery& uri) const
{
    return provider()->isOpened(uri);
}

RetVal<bool> Interactive::isOpened(const Uri& uri) const
{
    return provider()->isOpened(uri);
}

async::Channel<Uri> Interactive::opened() const
{
    return provider()->opened();
}

void Interactive::raise(const UriQuery& uri)
{
    provider()->raise(uri);
}

async::Promise<Ret> Interactive::close(const UriQuery& uri)
{
    return provider()->close(uri);
}

async::Promise<Ret> Interactive::close(const Uri& uri)
{
    return provider()->close(uri);
}

Ret Interactive::closeSync(const UriQuery& uri)
{
    return provider()->closeSync(uri);
}

Ret Interactive::closeAllDialogsSync()
{
    return provider()->closeAllDialogsSync();
}

ValCh<Uri> Interactive::currentUri() const
{
    return provider()->currentUri();
}

RetVal<bool> Interactive::isCurrentUriDialog() const
{
    return provider()->isCurrentUriDialog();
}

std::vector<Uri> Interactive::stack() const
{
    return provider()->stack();
}

Ret Interactive::openUrl(const std::string& url) const
{
    return openUrl(QUrl(QString::fromStdString(url)));
}

Ret Interactive::openUrl(const QUrl& url) const
{
    return QDesktopServices::openUrl(url);
}

Ret Interactive::isAppExists(const std::string& appIdentifier) const
{
#ifdef Q_OS_MACOS
    return MacOSInteractiveHelper::isAppExists(appIdentifier);
#else
    NOT_IMPLEMENTED;
    UNUSED(appIdentifier);
    return false;
#endif
}

Ret Interactive::canOpenAppSync(const UriQuery& uri) const
{
#ifdef Q_OS_MACOS
    return MacOSInteractiveHelper::canOpenAppSync(uri);
#else
    NOT_IMPLEMENTED;
    UNUSED(uri);
    return false;
#endif
}

async::Promise<Ret> Interactive::canOpenApp(const UriQuery& uri) const
{
#ifdef Q_OS_MACOS
    return MacOSInteractiveHelper::canOpenApp(uri);
#elif defined(Q_OS_WIN)
    return WinInteractiveHelper::canOpenApp(uri);
#else
    UNUSED(uri);
    return async::make_promise<Ret>([](auto resolve, auto) {
        return resolve(make_ret(Ret::Code::NotImplemented));
    });
#endif
}

async::Promise<Ret> Interactive::openApp(const UriQuery& uri) const
{
#ifdef Q_OS_MACOS
    return MacOSInteractiveHelper::openApp(uri);
#elif defined(Q_OS_WIN)
    return WinInteractiveHelper::openApp(uri);
#else
    UNUSED(uri);
    return async::Promise<Ret>([](auto, auto reject) {
        Ret ret = make_ret(Ret::Code::NotImplemented);
        return reject(ret.code(), ret.text());
    });
#endif
}

Ret Interactive::revealInFileBrowser(const io::path_t& filePath) const
{
#ifdef Q_OS_ANDROID
    // On Android the exported file only exists behind a SAF/MediaStore URI; the
    // staging path is app-private and cannot be handed to a file manager. Look
    // up the real destination of this staged file and open its folder in the
    // system Files app instead.
    const QString stagedPath = filePath.toQString();
    SafSaveTarget target = s_safSaveTargets.value(stagedPath);
    if (target.uri.isEmpty()) {
        const QString fileName = QFileInfo(stagedPath).fileName();
        int matches = 0;
        for (auto it = s_safSaveTargets.cbegin(); it != s_safSaveTargets.cend(); ++it) {
            if (QFileInfo(it.key()).fileName() == fileName && !fileName.isEmpty()) {
                target = it.value();
                ++matches;
            }
        }
        if (matches != 1) {
            target = SafSaveTarget();
        }
    }
    if (!target.uri.isEmpty()) {
        const QString rel = androidSafRelativePathForUri(target.uri);
        if (androidOpenSafFolder(rel)) {
            return make_ok();
        }
        LOGE() << "ANDROID failed to open destination folder for" << target.uri;
        return make_ret(Ret::Code::UnknownError);
    }

    // A direct path in shared storage (the normal Downloads export path).
    QString directPath = stagedPath;
    static const QString rootPrefix = "/storage/emulated/0/";
    if (!directPath.startsWith(rootPrefix)) {
        const QString external = androidExternalStoragePath(stagedPath);
        if (!external.isEmpty()) {
            directPath = external;
        }
    }
    if (directPath.startsWith(rootPrefix)) {
        const QString rel = directPath.mid(rootPrefix.size());
        const int slash = rel.lastIndexOf('/');
        const QString folder = slash >= 0 ? rel.left(slash) : QString();
        if (androidOpenSafFolder(folder)) {
            return make_ok();
        }
    }
    return make_ret(Ret::Code::NotSupported);
#elif defined(Q_OS_MACOS)
    if (MacOSInteractiveHelper::revealInFinder(filePath)) {
        return true;
    }
#elif defined(Q_OS_WIN)
    QString command = QLatin1String("explorer /select,%1").arg(QDir::toNativeSeparators(filePath.toQString()));
    if (QProcess::startDetached(command, QStringList())) {
        return true;
    }
#endif
    io::path_t dirPath = io::dirpath(filePath);
    return openUrl(QUrl::fromLocalFile(dirPath.toQString()));
}
