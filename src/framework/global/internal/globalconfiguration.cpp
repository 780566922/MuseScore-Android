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
#include "globalconfiguration.h"

#include <QString>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QDirIterator>

#include "settings.h"

#include "muse_framework_config.h"

#include "log.h"

using namespace muse;

static const Settings::Key BACKUP_KEY("global", "application/backup/subfolder");
static const Settings::Key DEV_MODE_ENABLED_KEY("global", "application/devModeEnabled");
static const Settings::Key METRIC_UNIT_KEY("global", "application/metricUnit");
static const Settings::Key HIGH_RESOLUTION_TIMERS("global", "application/highResolutionTimers");

static const std::string MUSESCORE_URL("https://www.musescore.org/");
static const std::string MUSEHUB_WEB_URL("https://www.musehub.com/");

void GlobalConfiguration::init()
{
    settings()->setDefaultValue(DEV_MODE_ENABLED_KEY, Val(application()->unstable()));
    settings()->setDefaultValue(HIGH_RESOLUTION_TIMERS, Val(false));
}

io::path_t GlobalConfiguration::appBinPath() const
{
    return QCoreApplication::applicationFilePath();
}

io::path_t GlobalConfiguration::appBinDirPath() const
{
    return io::path_t(QCoreApplication::applicationDirPath());
}

io::path_t GlobalConfiguration::appDataPath() const
{
    if (m_appDataPath.empty()) {
        m_appDataPath = resolveAppDataPath();
    }
    return m_appDataPath;
}

QString GlobalConfiguration::resolveAppDataPath() const
{
#ifdef Q_OS_WIN
    QDir dir(QCoreApplication::applicationDirPath() + QString("/../"));
    return dir.absolutePath() + "/";
#elif defined(Q_OS_MAC)
    QDir dir(QCoreApplication::applicationDirPath() + QString("/../Resources"));
    return dir.absolutePath() + "/";
#elif defined(Q_OS_WASM)
    return "/files/share";
#elif defined(Q_OS_ANDROID)
    // Android has no system-wide share directory. Use the app's private data
    // directory and extract the bundled default SoundFont there on first launch.
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
             + "/share/" + QString(MUSE_APP_INSTALL_NAME));
    if (!dir.exists() && !dir.mkpath(".")) {
        LOGE() << "Failed to create Android share directory: " << dir.absolutePath();
        return dir.absolutePath() + "/";
    }

    const QString sfPath = dir.absoluteFilePath("MS Basic.sf3");
    if (!QFile::exists(sfPath)) {
        QFile src(":/android_soundfont/MS Basic.sf3");
        if (src.open(QIODevice::ReadOnly)) {
            QSaveFile dst(sfPath);
            bool ok = dst.open(QIODevice::WriteOnly);
            char buf[256 * 1024];
            qint64 n = 0;
            while (ok && (n = src.read(buf, sizeof(buf))) > 0) {
                if (dst.write(buf, n) != n) {
                    ok = false;
                }
            }
            if (src.error() != QFileDevice::NoError) {
                ok = false;
            }
            src.close();
            if (ok && dst.commit()) {
                LOGI() << "Extracted default SoundFont to " << sfPath;
            } else {
                dst.cancelWriting();
                LOGE() << "Failed to write default SoundFont: " << sfPath;
            }
        } else {
            LOGE() << "Failed to open bundled default SoundFont resource";
        }
    }

    // Extract the built-in workspace definition. WorkspaceConfiguration reads
    // Default.mws from appDataPath()/workspaces; without it the first launch
    // asserts on a missing default workspace.
    {
        const QString workspacesDirPath = dir.absoluteFilePath("workspaces");
        QDir().mkpath(workspacesDirPath);
        const QString srcPath = ":/android_workspaces/Default.mws";
        const QString dstPath = workspacesDirPath + "/Default.mws";
        QFile src(srcPath);
        if (src.exists() && src.open(QIODevice::ReadOnly)) {
            const QByteArray data = src.readAll();
            src.close();
            bool needsWrite = !QFileInfo::exists(dstPath) || QFileInfo(dstPath).size() != data.size();
            if (needsWrite) {
                QSaveFile dst(dstPath);
                bool ok = dst.open(QIODevice::WriteOnly);
                if (ok && dst.write(data) == data.size()) {
                    ok = dst.commit();
                } else {
                    ok = false;
                    dst.cancelWriting();
                }
                if (ok) {
                    LOGI() << "Extracted default workspace to " << dstPath;
                } else {
                    LOGE() << "Failed to write default workspace: " << dstPath;
                }
            }
        } else {
            LOGE() << "Failed to open bundled default workspace resource";
        }
    }

    // Android has no preinstalled extension directories. Create empty ones and
    // empty legacy configs so the extension/session loaders start cleanly.
    QDir(dir.absoluteFilePath("plugins")).mkpath(".");
    QDir(dir.absoluteFilePath("extensions")).mkpath(".");

    // Extract the bundled UI translations (appDataPath/locale is where the
    // languages module looks for *.qm files and languages.json).
    {
        const QString localeDirPath = dir.absoluteFilePath("locale");
        QDir().mkpath(localeDirPath);
        QDir resDir(":/android_locale");
        const QFileInfoList entries = resDir.entryInfoList(QDir::Files);
        for (const QFileInfo& fi : entries) {
            const QString dstPath = localeDirPath + "/" + fi.fileName();
            if (QFileInfo::exists(dstPath) && QFileInfo(dstPath).size() == fi.size()) {
                continue;
            }
            QFile src(fi.absoluteFilePath());
            if (!src.open(QIODevice::ReadOnly)) {
                LOGE() << "Failed to extract translation " << fi.fileName();
                continue;
            }
            QSaveFile dst(dstPath);
            bool ok = dst.open(QIODevice::WriteOnly);
            const QByteArray data = ok ? src.readAll() : QByteArray();
            if (ok && src.error() == QFileDevice::NoError && dst.write(data) == data.size()) {
                ok = dst.commit();
            } else {
                ok = false;
                dst.cancelWriting();
            }
            src.close();
            if (ok) {
                LOGI() << "Extracted translation to " << dstPath;
            } else {
                LOGE() << "Failed to extract translation " << fi.fileName();
            }
        }
    }

    // Extract the bundled score templates once (templatesPath() points at
    // appDataPath()/templates).
    {
        const QString templatesDirPath = dir.absoluteFilePath("templates");
        const QString resPrefix = ":/android_templates/";
        QDirIterator it(":/android_templates", QDir::Files, QDirIterator::Subdirectories);
        int extracted = 0;
        while (it.hasNext()) {
            const QString srcPath = it.next();
            const QString relPath = srcPath.mid(resPrefix.length());
            const QString dstPath = templatesDirPath + "/" + relPath;
            const QFileInfo srcInfo(srcPath);
            if (QFileInfo::exists(dstPath) && QFileInfo(dstPath).size() == srcInfo.size()) {
                continue;
            }
            QDir().mkpath(QFileInfo(dstPath).absolutePath());
            QFile src(srcPath);
            if (!src.open(QIODevice::ReadOnly)) {
                LOGE() << "Failed to read template resource " << relPath;
                continue;
            }
            QSaveFile dst(dstPath);
            bool ok = dst.open(QIODevice::WriteOnly);
            char buf[128 * 1024];
            qint64 n = 0;
            while (ok && (n = src.read(buf, sizeof(buf))) > 0) {
                if (dst.write(buf, n) != n) {
                    ok = false;
                }
            }
            if (src.error() != QFileDevice::NoError) {
                ok = false;
            }
            src.close();
            if (ok && dst.commit()) {
                ++extracted;
            } else {
                dst.cancelWriting();
                LOGE() << "Failed to extract template " << relPath;
            }
        }
        if (extracted > 0) {
            LOGI() << "Extracted Android templates: " << extracted << " files to " << templatesDirPath;
        }
    }

    const QString userBase = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString userPluginsDir = userBase + "/plugins";
    QDir().mkpath(userPluginsDir);
    const QString pluginsConfigPath = userPluginsDir + "/plugins.json";
    bool validPluginsConfig = false;
    if (QFile::exists(pluginsConfigPath)) {
        QFile cfg(pluginsConfigPath);
        if (cfg.open(QIODevice::ReadOnly)) {
            const QByteArray head = cfg.read(1);
            validPluginsConfig = (head == "[");
            cfg.close();
        }
    }
    if (!validPluginsConfig) {
        QFile cfg(pluginsConfigPath);
        if (cfg.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            cfg.write("[]");
            cfg.close();
        }
    }
    QDir().mkpath(userBase + "/session");
    const QString sessionPath = userBase + "/session/session.json";
    if (!QFile::exists(sessionPath)) {
        QFile session(sessionPath);
        if (session.open(QIODevice::WriteOnly)) {
            session.write("[]");
            session.close();
        }
    }
    return dir.absolutePath() + "/";
#else
    // Try relative path (needed for portable AppImage and non-standard installations)
    QDir dir(QCoreApplication::applicationDirPath() + QString("/../share/" MUSE_APP_INSTALL_NAME));
    if (dir.exists()) {
        return dir.absolutePath() + "/";
    }
    // Otherwise fall back to default location (e.g. if binary has moved relative to share)
    return QString(MUSE_APP_INSTALL_PREFIX "/share/" MUSE_APP_INSTALL_NAME);
#endif
}

io::path_t GlobalConfiguration::appConfigPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
}

io::path_t GlobalConfiguration::userAppDataPath() const
{
    if (m_userAppDataPath.empty()) {
        m_userAppDataPath = resolveUserAppDataPath();
    }
    return m_userAppDataPath;
}

QString GlobalConfiguration::resolveUserAppDataPath() const
{
#ifdef WIN_PORTABLE
    return QDir::cleanPath(QString("%1/../../../Data/settings").arg(QCoreApplication::applicationDirPath()));
#elif defined(Q_OS_WASM)
    return QString("/files/data");
#else
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
#endif
}

io::path_t GlobalConfiguration::userBackupPath() const
{
    return settings()->value(BACKUP_KEY).toString();
}

io::path_t GlobalConfiguration::userDataPath() const
{
    static io::path_t p = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/" + QCoreApplication::applicationName();
    return p;
}

io::path_t GlobalConfiguration::homePath() const
{
    static io::path_t p = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return p;
}

io::path_t GlobalConfiguration::downloadsPath() const
{
    static io::path_t p = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return p;
}

io::path_t GlobalConfiguration::documentsPath() const
{
    static io::path_t p = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return p;
}

io::path_t GlobalConfiguration::genericDataPath() const
{
    static io::path_t p = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return p;
}

bool GlobalConfiguration::useFactorySettings() const
{
    return false;
}

bool GlobalConfiguration::enableExperimental() const
{
    return false;
}

bool GlobalConfiguration::devModeEnabled() const
{
    return settings()->value(DEV_MODE_ENABLED_KEY).toBool();
}

void GlobalConfiguration::setDevModeEnabled(bool enabled)
{
    settings()->setSharedValue(DEV_MODE_ENABLED_KEY, Val(enabled));
}

bool GlobalConfiguration::metricUnit() const
{
    return settings()->value(METRIC_UNIT_KEY).toBool();
}

void GlobalConfiguration::setMetricUnit(bool metricUnit)
{
    settings()->setSharedValue(METRIC_UNIT_KEY, Val(metricUnit));
}

std::string GlobalConfiguration::museScoreUrl() const
{
    return MUSESCORE_URL;
}

std::string GlobalConfiguration::museHubWebUrl() const
{
    return MUSEHUB_WEB_URL;
}

bool GlobalConfiguration::highResolutionTimers() const
{
    return settings()->value(HIGH_RESOLUTION_TIMERS).toBool();
}
