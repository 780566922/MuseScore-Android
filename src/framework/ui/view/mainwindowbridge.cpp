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

#include "mainwindowbridge.h"

#include <QGuiApplication>
#include <QtMath>
#include <QTimer>
#include <QWindow>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#include <QCoreApplication>
#endif

#include "modularity/ioc.h"
#include "async/notification.h"

#include "log.h"

using namespace muse;
using namespace muse::ui;
using namespace muse::modularity;

MainWindowBridge::MainWindowBridge(QObject* parent)
    : QObject(parent), Contextable(muse::iocCtxForQmlObject(this)), m_window(nullptr)
{
    updateAndroidPlatformState();
}

MainWindowBridge::~MainWindowBridge()
{
    mainWindow()->deinit();
}

QWindow* MainWindowBridge::qWindow() const
{
    return m_window;
}

void MainWindowBridge::setWindow(QWindow* window)
{
    if (m_window != nullptr) {
        LOGW() << "Window for this MainWindowBridge is already set. Refusing to set it again.";
        return;
    }

    if (m_window) {
        windowsController()->unregWindow(m_window->winId());
    }

    m_window = window;

    emit windowChanged();

    init();

    if (m_window) {
        windowsController()->regWindow(m_window->winId());
    }
}

void MainWindowBridge::init()
{
    mainWindow()->init(this);

    updateFullScreen();
    connect(m_window, &QWindow::windowStateChanged, this, [this]() {
        updateFullScreen();
        scheduleAndroidSafeInsetsUpdate();
    });
#ifdef Q_OS_ANDROID
    //! Edge-to-edge is enforced for apps targeting Android 15+. Keep the QML
    //! layout clear of visible system bars and display cutouts, and refresh
    //! the values when the window is resized, shown or restored.
    connect(m_window, &QWindow::widthChanged, this, [this]() {
        scheduleAndroidSafeInsetsUpdate();
    });
    connect(m_window, &QWindow::heightChanged, this, [this]() {
        scheduleAndroidSafeInsetsUpdate();
    });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState) {
        scheduleAndroidSafeInsetsUpdate();
    });
    scheduleAndroidSafeInsetsUpdate();
#endif
}

void MainWindowBridge::updateAndroidPlatformState()
{
#ifdef Q_OS_ANDROID
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        return;
    }
    const jfloat value = context.callMethod<jfloat>("getAppliedUiScale", "()F");
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (value > 0.0f) {
        m_androidUiScale = value;
        emit androidPlatformStateChanged();
    }
#endif
}

void MainWindowBridge::scheduleAndroidSafeInsetsUpdate()
{
#ifdef Q_OS_ANDROID
    for (int delay : { 0, 120, 350 }) {
        QTimer::singleShot(delay, this, [this]() {
            updateAndroidSafeInsets();
        });
    }
#endif
}

void MainWindowBridge::updateAndroidSafeInsets()
{
#ifdef Q_OS_ANDROID
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        return;
    }
    QJniObject array = context.callObjectMethod("getSafeAreaInsets", "()[I");
    QJniEnvironment env;
    if (!array.isValid() || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return;
    }
    jintArray raw = array.object<jintArray>();
    if (!raw || env->GetArrayLength(raw) < 4) {
        return;
    }
    jint values[4] = { 0, 0, 0, 0 };
    env->GetIntArrayRegion(raw, 0, 4, values);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    const qreal dpr = m_window ? qreal(m_window->devicePixelRatio()) : 1.0;
    const qreal safeDpr = dpr > 0.0 ? dpr : 1.0;
    const QMargins logical(qCeil(values[0] / safeDpr), qCeil(values[1] / safeDpr),
                           qCeil(values[2] / safeDpr), qCeil(values[3] / safeDpr));
    if (logical != m_safeInsets) {
        m_safeInsets = logical;
        emit safeInsetsChanged();
    }
#endif
}

QString MainWindowBridge::filePath() const
{
    return m_window ? m_window->filePath() : "";
}

void MainWindowBridge::setFilePath(const QString& filePath)
{
    if (!m_window) {
        return;
    }

    if (filePath == m_window->filePath()) {
        return;
    }

    m_window->setFilePath(filePath);
    emit filePathChanged();
}

bool MainWindowBridge::fileModified() const
{
    return false;
}

void MainWindowBridge::setFileModified(bool /*modified*/)
{
}

void MainWindowBridge::showOnBack()
{
    m_window->lower();
}

void MainWindowBridge::showOnFront()
{
#ifdef Q_OS_MAC
    // On macOS, this simple way of raising the window works just fine
    // (and the other way causes problems, since calling `show()` resizes the window if it was sized to fill the screen)
    m_window->setWindowStates(m_window->windowStates() & ~Qt::WindowMinimized);
    m_window->raise();
#else
    struct Holder {
        QMetaObject::Connection conn;
    };

    Holder* h = new Holder();
    h->conn = QObject::connect(m_window, &QWindow::activeChanged, [this, h]() {
        if (m_window->isActive()) {
            m_window->raise();
        }

        QObject::disconnect(h->conn);
        delete h;
    });
    m_window->show();
    m_window->requestActivate();
#endif
}

bool MainWindowBridge::isFullScreen() const
{
    return m_isFullScreen;
}

async::Notification MainWindowBridge::isFullScreenChanged() const
{
    return m_isFullScreenChanged;
}

void MainWindowBridge::toggleFullScreen()
{
    if (!m_window) {
        return;
    }

    if (isFullScreen()) {
#ifdef Q_OS_ANDROID
        m_window->setWindowState(Qt::WindowMaximized);
#else
        m_window->setVisibility(m_windowVisibility);
#endif
    } else {
        m_windowVisibility = m_window->visibility();
        m_window->setVisibility(QWindow::FullScreen);
    }
}

void MainWindowBridge::updateFullScreen()
{
    bool isFullScreen = m_window ? m_window->windowStates().testFlag(Qt::WindowFullScreen) : false;
    if (isFullScreen == m_isFullScreen) {
        return;
    }

    m_isFullScreen = isFullScreen;
    m_isFullScreenChanged.notify();
}

QScreen* MainWindowBridge::screen() const
{
    return m_window ? m_window->screen() : nullptr;
}

void MainWindowBridge::showMinimizedWithSavePreviousState()
{
    // On Windows, QWindow::showMinimized() doesn't store the previous state of the window.
    // Thus, it will always be restored to a windowed state once clicked on from the task bar, even
    // if it was maximized before.
    // Using setWindowStates, we can remember the previous state and restore it correctly
    // when the window is shown again.
    m_window->setWindowStates(Qt::WindowMinimized | m_window->windowStates());
}
