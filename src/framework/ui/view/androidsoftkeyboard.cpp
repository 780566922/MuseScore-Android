/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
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

#include "androidsoftkeyboard.h"

#ifdef Q_OS_ANDROID

#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodQueryEvent>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QTouchEvent>
#include <QWindow>

#include "log.h"

using namespace muse;
using namespace muse::ui;

namespace {
class AndroidSoftKeyboardController : public QObject
{
public:
    explicit AndroidSoftKeyboardController(QObject* parent)
        : QObject(parent)
    {
        m_checkTimer.setSingleShot(true);
        connect(&m_checkTimer, &QTimer::timeout, this, [this]() {
            maybeShow();
        });
        qApp->installEventFilter(this);
        connect(qApp, &QGuiApplication::focusObjectChanged, this, [this](QObject*) {
            scheduleCheck();
        });
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        Q_UNUSED(watched);

        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchEnd: {
            QTouchEvent* touch = static_cast<QTouchEvent*>(event);
            if (touch && !touch->points().isEmpty()) {
                m_lastTouchPos = touch->points().constFirst().position();
                m_lastInputWasTouch = true;
                scheduleCheck();
            }
            break;
        }
        case QEvent::MouseButtonPress: {
            QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
            if (mouse && mouse->source() != Qt::MouseEventSynthesizedByQt
                && mouse->source() != Qt::MouseEventSynthesizedBySystem) {
                m_lastInputWasTouch = false;
            }
            break;
        }
        case QEvent::TabletPress:
        case QEvent::KeyPress:
            m_lastInputWasTouch = false;
            break;
        default:
            break;
        }

        return false;
    }

private:
    static bool focusAcceptsTextInput()
    {
        QObject* focus = QGuiApplication::focusObject();
        if (!focus) {
            return false;
        }

        QInputMethodQueryEvent query(Qt::ImEnabled | Qt::ImHints);
        QCoreApplication::sendEvent(focus, &query);
        return query.value(Qt::ImEnabled).toBool();
    }

    static bool focusContains(const QPointF& pos)
    {
        QObject* focus = QGuiApplication::focusObject();
        QQuickItem* item = qobject_cast<QQuickItem*>(focus);
        if (!item || !item->window()) {
            return true;
        }

        const QRectF sceneRect = item->mapRectToScene(QRectF(0.0, 0.0, item->width(), item->height()));
        return sceneRect.contains(pos);
    }

    static bool hasHardwareKeyboard()
    {
        QJniObject context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid()) {
            return false;
        }

        jboolean result = context.callMethod<jboolean>("hasHardwareKeyboard", "()Z");
        QJniEnvironment env;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return false;
        }
        return result;
    }

    void scheduleCheck()
    {
        if (!m_lastInputWasTouch || m_checkTimer.isActive()) {
            return;
        }

        //! Let the touch finish its focus change before deciding; the pointer
        //! position recorded above is the one that picked the field.
        m_checkTimer.start(60);
    }

    void maybeShow()
    {
        if (!m_lastInputWasTouch || !focusAcceptsTextInput() || !focusContains(m_lastTouchPos)) {
            return;
        }

        if (hasHardwareKeyboard()) {
            return;
        }

        QInputMethod* inputMethod = QGuiApplication::inputMethod();
        if (!inputMethod) {
            return;
        }

        inputMethod->update(Qt::ImQueryAll);
        inputMethod->show();
    }

    QTimer m_checkTimer;
    QPointF m_lastTouchPos;
    bool m_lastInputWasTouch = false;
};
}

void muse::ui::installAndroidSoftKeyboardSupport()
{
    static AndroidSoftKeyboardController* controller = nullptr;
    if (controller) {
        return;
    }

    controller = new AndroidSoftKeyboardController(qApp);
}
#endif
