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

#pragma once

#include <QObject>
#include <QMargins>
#include <QWindow>

#include "async/notification.h"

#include "modularity/ioc.h"
#include "ui/imainwindow.h"
#include "ui/iwindowscontroller.h"

namespace muse::ui {
class MainWindowBridge : public QObject, public Contextable
{
    Q_OBJECT

    Q_PROPERTY(QWindow * window READ qWindow WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(QString filePath READ filePath WRITE setFilePath NOTIFY filePathChanged)
    Q_PROPERTY(bool fileModified READ fileModified WRITE setFileModified NOTIFY fileModifiedChanged)
    Q_PROPERTY(qreal androidUiScale READ androidUiScale NOTIFY androidPlatformStateChanged)
    Q_PROPERTY(int safeInsetLeft READ safeInsetLeft NOTIFY safeInsetsChanged)
    Q_PROPERTY(int safeInsetTop READ safeInsetTop NOTIFY safeInsetsChanged)
    Q_PROPERTY(int safeInsetRight READ safeInsetRight NOTIFY safeInsetsChanged)
    Q_PROPERTY(int safeInsetBottom READ safeInsetBottom NOTIFY safeInsetsChanged)

    ContextInject<IMainWindow> mainWindow = { this };
    ContextInject<IWindowsController> windowsController = { this };

public:
    explicit MainWindowBridge(QObject* parent = nullptr);
    ~MainWindowBridge();

    QWindow* qWindow() const;

    QString filePath() const;
    virtual bool fileModified() const;

    void showOnBack();
    void showOnFront();

    bool isFullScreen() const;
    async::Notification isFullScreenChanged() const;
    void toggleFullScreen();

    QScreen* screen() const;

    qreal androidUiScale() const { return m_androidUiScale; }
    int safeInsetLeft() const { return m_safeInsets.left(); }
    int safeInsetTop() const { return m_safeInsets.top(); }
    int safeInsetRight() const { return m_safeInsets.right(); }
    int safeInsetBottom() const { return m_safeInsets.bottom(); }

    Q_INVOKABLE void showMinimizedWithSavePreviousState();

signals:
    void windowChanged();
    void filePathChanged();
    void fileModifiedChanged();
    void androidPlatformStateChanged();
    void safeInsetsChanged();

protected:
    virtual void init();

    QWindow* m_window = nullptr;

    QWindow::Visibility m_windowVisibility = QWindow::AutomaticVisibility;

private slots: // Should only be used from QML
    void setWindow(QWindow* window);
    void setFilePath(const QString& filePath);
    virtual void setFileModified(bool modified);

private:
    void updateFullScreen();
    void updateAndroidPlatformState();
    void scheduleAndroidSafeInsetsUpdate();
    void updateAndroidSafeInsets();

    bool m_isFullScreen = false;
    qreal m_androidUiScale = 1.0;
    QMargins m_safeInsets;
    async::Notification m_isFullScreenChanged;
};
}
