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

#include "dialogview.h"

#include <QApplication>
#include <QMouseEvent>
#include <QQuickView>
#include <QScreen>
#include <QStyle>

#ifdef Q_OS_MAC
#include "internal/platform/macos/macoswindowlevelcontroller.h"
#endif

#include "log.h"

using namespace Qt::Literals::StringLiterals;

using namespace muse::uicomponents;

static const int DIALOG_WINDOW_FRAME_HEIGHT(20);

DialogView::DialogView(QQuickItem* parent)
    : WindowView(parent)
{
    setObjectName("DialogView");
    setRetCode(Ret::Code::Ok);

    // Reposition open dialogs when the main window changes (e.g. device
    // rotation on Android: the screen and the main window resize).
    qApp->installEventFilter(this);
}

void DialogView::initView()
{
#ifdef Q_OS_ANDROID
    QQuickWindow::setDefaultAlphaBuffer(true);
#else
    QQuickWindow::setDefaultAlphaBuffer(m_frameless);
#endif

    WindowView::initView();

    m_view->setFlags(Qt::Dialog);
    m_view->setIcon(QIcon(uiConfiguration()->appIconPath().toString()));

#ifdef Q_OS_ANDROID
    // NOTE: on Android the rounded panel and its shadow are painted by QML
    m_view->setColor(QColor(Qt::transparent));
#else
    if (m_frameless) {
        m_view->setColor(QColor(Qt::transparent));
    } else {
        auto updateBackgroundColor = [this]() {
            if (!m_view) {
                return;
            }

            QString bgColorStr = uiConfiguration()->currentTheme().values.value(ui::BACKGROUND_PRIMARY_COLOR).toString();
            m_view->setColor(QColor(bgColorStr));
        };

        uiConfiguration()->currentThemeChanged().onNotify(this, updateBackgroundColor);

        updateBackgroundColor();
    }
#endif
}

void DialogView::beforeOpen()
{
    IF_ASSERT_FAILED(m_view) {
        return;
    }

    //! NOTE Set default title
    if (m_title.isEmpty()) {
        setTitle(application()->title());
    }

    m_view->setTitle(m_title);
    m_view->setFlag(Qt::FramelessWindowHint, m_frameless);

#ifdef MUSE_MODULE_UI_DISABLE_MODALITY
    m_view->setModality(Qt::NonModal);
#else
    m_view->setModality(m_modal ? Qt::ApplicationModal : Qt::NonModal);
#endif

    //! NOTE ok will be if they call accept
    setRetCode(Ret::Code::Cancel);

    windowsController()->regWindow(m_view->winId());
    m_windowRegistered = true;
}

void DialogView::onHidden()
{
    WindowView::onHidden();

    if (m_windowRegistered) {
        m_windowRegistered = false;
        windowsController()->unregWindow(m_view->winId());
    }
}

void DialogView::afterShow()
{
#ifdef Q_OS_MAC
    if (m_alwaysAboveApp) {
        MacOSWindowLevelController::setAlwaysAboveApp(m_view);
    }
#endif
}

void DialogView::updateGeometry()
{
    QRect anchorRect = currentScreenGeometry();

    const QWindow* qMainWindow = mainWindow()->qWindow();
    bool mainWindowVisible = qMainWindow->isVisible();
    QRect referenceRect = qMainWindow->geometry();

    if (referenceRect.isEmpty() || !mainWindowVisible) {
        referenceRect = anchorRect;
    }

    QRect dlgRect = viewGeometry();

    // position the dialog in the center of the main window
    dlgRect.moveLeft(referenceRect.x() + (referenceRect.width() - dlgRect.width()) / 2);
    dlgRect.moveTop(referenceRect.y() + (referenceRect.height() - dlgRect.height()) / 2 + DIALOG_WINDOW_FRAME_HEIGHT);

    // On Android the title bar is drawn inside the dialog window, so the
    // system does not reserve extra space above the window for it.
#ifdef Q_OS_ANDROID
    const int systemTitleBarHeight = 0;
#else
    const int systemTitleBarHeight = QApplication::style()->pixelMetric(QStyle::PM_TitleBarHeight);
#endif

    if (dlgRect.left() <= anchorRect.left()) {
        dlgRect.moveLeft(anchorRect.left() + DIALOG_WINDOW_FRAME_HEIGHT);
    }

    if (dlgRect.top() - systemTitleBarHeight <= anchorRect.top()) {
        dlgRect.moveTop(anchorRect.top() + systemTitleBarHeight + DIALOG_WINDOW_FRAME_HEIGHT);
    }

    if (dlgRect.right() >= anchorRect.right()) {
        dlgRect.moveRight(anchorRect.right() - DIALOG_WINDOW_FRAME_HEIGHT);
    }

    if (dlgRect.bottom() >= anchorRect.bottom()) {
        dlgRect.moveBottom(anchorRect.bottom() - DIALOG_WINDOW_FRAME_HEIGHT);
    }

    // if after moving the dialog does not fit on the screen, then adjust the size of the dialog
    if (!anchorRect.contains(dlgRect)) {
        anchorRect -= QMargins(DIALOG_WINDOW_FRAME_HEIGHT, DIALOG_WINDOW_FRAME_HEIGHT + systemTitleBarHeight,
                               DIALOG_WINDOW_FRAME_HEIGHT, DIALOG_WINDOW_FRAME_HEIGHT);
        dlgRect = anchorRect.intersected(dlgRect);
    }

    m_globalPos = dlgRect.topLeft();

    const int margin = frameMargin();
    setContentWidth(qMax(0, dlgRect.width() - margin * 2));
    setContentHeight(qMax(0, dlgRect.height() - titleBarHeight() - margin * 2));
}

QRect DialogView::viewGeometry() const
{
    const int margin = frameMargin();
    return QRect(m_globalPos.toPoint(), QSize(contentWidth() + margin * 2, contentHeight() + titleBarHeight() + margin * 2));
}

int DialogView::titleBarHeight() const
{
#ifdef Q_OS_ANDROID
    return m_frameless ? 0 : 40;
#else
    return 0;
#endif
}

int DialogView::frameMargin() const
{
#ifdef Q_OS_ANDROID
    return m_frameless ? 0 : 10;
#else
    return 0;
#endif
}

void DialogView::repositionWindowIfNeed()
{
    if (!isOpened() || !m_view) {
        return;
    }

    m_globalPos = QPointF(); // invalidate, so viewGeometry() uses the current content size

    updateGeometry();

    m_view->setGeometry(viewGeometry());
    m_view->requestActivate();

    m_globalPos = QPointF(); // invalidate
}

bool DialogView::eventFilter(QObject* watched, QEvent* event)
{
    if (m_draggingWindow && m_view) {
        if (event->type() == QEvent::MouseMove) {
            const QMouseEvent* mouseEvent = static_cast<const QMouseEvent*>(event);
            // Throttle window moves to ~30 Hz. setPosition() on Android is
            // asynchronous; moving on every 120 Hz sample while the platform
            // has not applied the previous move feeds stale coordinates back
            // into the drag and can make the window oscillate.
            constexpr qint64 kDragMoveIntervalMs = 32;
            if (m_dragMoveThrottle.isValid() && m_dragMoveThrottle.elapsed() < kDragMoveIntervalMs) {
                return WindowView::eventFilter(watched, event);
            }

            // Smooth the pointer first, then only move when the filtered
            // position leaves an 8dp deadband (Android's default touch slop,
            // ViewConfiguration.TOUCH_SLOP = 8dp) around the drag anchor.
            // Qt logical pixels map to Android dp, so this threshold is
            // density-independent on every screen. Both the low-pass filter and
            // the deadband are needed: a stationary finger reports small
            // tremor samples and without them the window shakes wildly.
            const QPointF rawPos = mouseEvent->globalPosition();
            if (!m_dragFilterInitialized) {
                m_dragFilteredScreenPos = rawPos;
                m_dragFilterInitialized = true;
            }
            constexpr qreal kDragSmoothing = 0.45;
            m_dragFilteredScreenPos += (rawPos - m_dragFilteredScreenPos) * kDragSmoothing;
            const QPointF delta = m_dragFilteredScreenPos - m_dragAnchorScreenPos;

            constexpr qreal kDragTouchSlop = 8.0;
            if (qAbs(delta.x()) >= kDragTouchSlop || qAbs(delta.y()) >= kDragTouchSlop) {
                QPoint newPos = (m_dragAnchorWindowPos + delta).toPoint();

                if (QScreen* screen = m_view->screen()) {
                    const QRect avail = screen->availableGeometry();
                    const int minVisible = 80;
                    const int maxX = qMax(avail.left(), avail.right() - minVisible);
                    const int minX = qMin(avail.left() - m_view->width() + minVisible, maxX);
                    const int maxY = qMax(avail.top(), avail.bottom() - titleBarHeight());
                    newPos.setX(qBound(minX, newPos.x(), maxX));
                    newPos.setY(qBound(avail.top(), newPos.y(), maxY));
                }

                if (newPos != m_view->position()) {
                    m_globalPos = QPointF(newPos);
                    m_view->setPosition(newPos);
                    m_dragMoveThrottle.restart();
                }

                m_dragAnchorWindowPos = QPointF(newPos);
                m_dragAnchorScreenPos = m_dragFilteredScreenPos;
            }
        } else if (event->type() == QEvent::MouseButtonRelease
                   || event->type() == QEvent::TouchEnd
                   || event->type() == QEvent::TouchCancel) {
            m_draggingWindow = false;
        }
    }

    if (isOpened() && m_view) {
        const QWindow* mainWindowWindow = mainWindow()->qWindow();
        if (watched == mainWindowWindow
            && (event->type() == QEvent::Resize
                || event->type() == QEvent::Move
                || event->type() == QEvent::ScreenChangeInternal)) {
            repositionWindowIfNeed();
        }
    }

    return WindowView::eventFilter(watched, event);
}

void DialogView::beginWindowDrag(const QPointF& localPos)
{
    if (!m_view) {
        return;
    }

    m_draggingWindow = true;
    m_dragPointInWindow = localPos;
    m_dragAnchorWindowPos = QPointF(m_view->position());
    m_dragAnchorScreenPos = m_dragAnchorWindowPos + localPos;
    m_dragFilteredScreenPos = m_dragAnchorScreenPos;
    m_dragFilterInitialized = false;
    m_dragMoveThrottle.invalidate();
    m_view->requestActivate();
}

void DialogView::endWindowDrag()
{
    m_draggingWindow = false;
}

QString DialogView::title() const
{
    return m_title;
}

void DialogView::setTitle(QString title)
{
    if (m_title == title) {
        return;
    }

    m_title = title;
    emit titleChanged(m_title);

    if (isOpened()) {
        m_view->setTitle(title);
    }
}

QString DialogView::objectId() const
{
    return m_objectId;
}

void DialogView::setObjectId(QString objectId)
{
    if (m_objectId == objectId) {
        return;
    }

    m_objectId = objectId;
    emit objectIdChanged(m_objectId);
}

bool DialogView::modal() const
{
    return m_modal;
}

void DialogView::setModal(bool modal)
{
    if (m_modal == modal) {
        return;
    }

    m_modal = modal;
    emit modalChanged(m_modal);
}

bool DialogView::frameless() const
{
    return m_frameless;
}

void DialogView::setFrameless(bool frameless)
{
    if (m_frameless == frameless) {
        return;
    }

    m_frameless = frameless;
    emit framelessChanged(m_frameless);
}

bool DialogView::resizable() const
{
    return m_resizable;
}

void DialogView::setResizable(bool resizable)
{
    if (m_resizable == resizable) {
        return;
    }

    m_resizable = resizable;
    emit resizableChanged(m_resizable);

    if (isOpened()) {
        updateSize(m_view->size());
    }
}

bool DialogView::alwaysAboveApp() const
{
    return m_alwaysAboveApp;
}

void DialogView::setAlwaysAboveApp(bool alwaysAbove)
{
    if (m_alwaysAboveApp == alwaysAbove) {
        return;
    }

    m_alwaysAboveApp = alwaysAbove;
    emit alwaysAboveAppChanged();
}

QVariantMap DialogView::ret() const
{
    return m_ret;
}

void DialogView::setRet(QVariantMap ret)
{
    if (m_ret == ret) {
        return;
    }

    m_ret = ret;
    emit retChanged(m_ret);
}

void DialogView::setRetCode(Ret::Code code)
{
    QVariantMap ret;
    ret[u"errcode"_s] = static_cast<int>(code);
    setRet(ret);
}

void DialogView::show()
{
    open();
}

void DialogView::hide()
{
    close();
}

void DialogView::raise()
{
    if (isOpened()) {
        m_view->raise();
    }
}

void DialogView::accept()
{
    setRetCode(Ret::Code::Ok);
    close();
}

void DialogView::reject(int code)
{
    if (code > 0) {
        setRetCode(static_cast<Ret::Code>(code));
    } else {
        setRetCode(Ret::Code::Cancel);
    }

    close();
}
