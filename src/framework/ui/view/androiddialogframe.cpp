/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-CLA-applies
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

#include "androiddialogframe.h"

#ifdef Q_OS_ANDROID

#include <QApplication>
#include <QColor>
#include <QDialog>
#include <QElapsedTimer>
#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>

namespace {
constexpr int kTitleBarHeight = 40;
constexpr int kCloseButtonWidth = 44;
constexpr int kFrameMargin = 14;
constexpr int kPanelPadding = 8;
constexpr int kContentInset = kFrameMargin + kPanelPadding;
constexpr int kPanelRadius = 8;

class AndroidDialogPanel : public QWidget
{
public:
    explicit AndroidDialogPanel(QDialog* dialog)
        : QWidget(dialog)
    {
        setObjectName("AndroidDialogPanel");
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAutoFillBackground(false);

        auto* shadow = new QGraphicsDropShadowEffect(this);
        shadow->setBlurRadius(28);
        shadow->setOffset(0, 3);
        shadow->setColor(QColor(0, 0, 0, 110));
        setGraphicsEffect(shadow);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QPalette pal = palette();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

        QPainterPath path;
        path.addRoundedRect(r, kPanelRadius, kPanelRadius);
        p.fillPath(path, pal.color(QPalette::Window));

        QColor border = pal.color(QPalette::Mid);
        border.setAlpha(130);
        p.setPen(QPen(border, 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
};

class AndroidDialogTitleBar : public QWidget
{
public:
    explicit AndroidDialogTitleBar(QDialog* dialog, AndroidDialogPanel* panel)
        : QWidget(dialog), m_dialog(dialog), m_panel(panel)
    {
        setObjectName("AndroidDialogTitleBar");
        setMouseTracking(true);
        setAttribute(Qt::WA_NoMousePropagation, true);
        m_dialog->installEventFilter(this);
        updateFrameGeometry();
        raise();
    }

    void updateFrameGeometry()
    {
        const QRect panelRect = m_dialog->rect().adjusted(kFrameMargin, kFrameMargin, -kFrameMargin, -kFrameMargin);
        if (m_panel) {
            m_panel->setGeometry(panelRect);
            m_panel->lower();
        }
        setGeometry(panelRect.x(), panelRect.y(), panelRect.width(), kTitleBarHeight);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_dialog) {
            if (event->type() == QEvent::Resize) {
                updateFrameGeometry();
                raise();
            } else if (event->type() == QEvent::WindowTitleChange) {
                update();
            } else if (event->type() == QEvent::Show) {
                updateFrameGeometry();
                raise();
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QPalette pal = palette();

        p.setPen(pal.color(QPalette::Mid));
        p.drawLine(0, height() - 1, width(), height() - 1);

        const QRect close = closeRect();
        if (m_closePressed) {
            p.fillRect(close, pal.color(QPalette::Highlight));
        } else if (m_closeHover) {
            p.setRenderHint(QPainter::Antialiasing, true);
            QColor hover = pal.color(QPalette::Mid);
            hover.setAlpha(110);
            p.setPen(Qt::NoPen);
            p.setBrush(hover);
            p.drawRoundedRect(close.adjusted(8, 6, -8, -6), 4, 4);
        }

        const QColor fg = pal.color(QPalette::WindowText);
        p.setPen(fg);
        p.setRenderHint(QPainter::Antialiasing, true);

        QFont titleFont = font();
        p.setFont(titleFont);
        const QRect textRect(14, 0, qMax(0, width() - 14 - kCloseButtonWidth - 6), height());
        const QString title = fontMetrics().elidedText(m_dialog->windowTitle(), Qt::ElideRight, textRect.width());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, title);

        const QPoint c = close.center();
        const int r = 6;
        p.setPen(QPen(m_closePressed ? pal.color(QPalette::HighlightedText) : fg, 1.6));
        p.drawLine(c + QPoint(-r, -r), c + QPoint(r, r));
        p.drawLine(c + QPoint(-r, r), c + QPoint(r, -r));
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }

        if (closeRect().contains(event->position().toPoint())) {
            m_closePressed = true;
            update();
        } else {
            m_dragging = true;
            m_anchorGlobal = event->globalPosition();
            m_anchorWindowPos = QPointF(m_dialog->pos());
            m_filteredGlobal = m_anchorGlobal;
            m_filterInitialized = false;
            m_moveThrottle.invalidate();
            setCursor(Qt::ClosedHandCursor);
        }
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();

        if (m_dragging) {
            // Same throttle as DialogView: Android window moves are async, so
            // do not consume high-frequency samples while the previous move is
            // still being applied by the platform.
            constexpr qint64 kDragMoveIntervalMs = 32;
            if (m_moveThrottle.isValid() && m_moveThrottle.elapsed() < kDragMoveIntervalMs) {
                event->accept();
                return;
            }
            // Same algorithm as DialogView: exponential smoothing + 8dp touch
            // slop (ViewConfiguration.TOUCH_SLOP). Qt logical pixels are dp.
            const QPointF rawPos = event->globalPosition();
            if (!m_filterInitialized) {
                m_filteredGlobal = rawPos;
                m_filterInitialized = true;
            }
            constexpr qreal kDragSmoothing = 0.45;
            m_filteredGlobal += (rawPos - m_filteredGlobal) * kDragSmoothing;
            const QPointF delta = m_filteredGlobal - m_anchorGlobal;

            constexpr qreal kDragTouchSlop = 8.0;
            if (qAbs(delta.x()) >= kDragTouchSlop || qAbs(delta.y()) >= kDragTouchSlop) {
                QPoint target = (m_anchorWindowPos + delta).toPoint();
                if (QScreen* screen = m_dialog->screen()) {
                    const QRect avail = screen->availableGeometry();
                    const int minVisible = 80;
                    const int maxX = qMax(avail.left(), avail.right() - minVisible);
                    const int minX = qMin(avail.left() - m_dialog->width() + minVisible, maxX);
                    const int maxY = qMax(avail.top(), avail.bottom() - kTitleBarHeight);
                    target.setX(qBound(minX, target.x(), maxX));
                    target.setY(qBound(avail.top(), target.y(), maxY));
                }
                if (target != m_dialog->pos()) {
                    m_dialog->move(target);
                    m_moveThrottle.restart();
                }
                m_anchorWindowPos = QPointF(target);
                m_anchorGlobal = m_filteredGlobal;
            }
            event->accept();
            return;
        }

        const bool hover = closeRect().contains(pos);
        if (m_closePressed != hover && m_closePressed) {
            m_closePressed = hover;
            update();
        } else if (m_closeHover != hover && !m_closePressed) {
            m_closeHover = hover;
            setCursor(hover ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            if (m_closePressed) {
                const bool inside = closeRect().contains(event->position().toPoint());
                m_closePressed = false;
                update();
                if (inside) {
                    m_dialog->close();
                }
            }
            m_dragging = false;
            unsetCursor();
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        m_closeHover = false;
        m_closePressed = false;
        unsetCursor();
        update();
        QWidget::leaveEvent(event);
    }

private:
    QRect closeRect() const
    {
        return QRect(width() - kCloseButtonWidth, 0, kCloseButtonWidth, height());
    }

    QDialog* m_dialog = nullptr;
    AndroidDialogPanel* m_panel = nullptr;
    bool m_dragging = false;
    bool m_closeHover = false;
    bool m_closePressed = false;
    QPointF m_anchorGlobal;
    QPointF m_anchorWindowPos;
    QPointF m_filteredGlobal;
    bool m_filterInitialized = false;
    QElapsedTimer m_moveThrottle;
};

class AndroidDialogFrameFilter : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::Show) {
            QDialog* dialog = qobject_cast<QDialog*>(watched);
            if (dialog && dialog->isWindow() && !dialog->property("_museAndroidDialogFrame").toBool()) {
                decorate(dialog);
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    static void decorate(QDialog* dialog)
    {
        dialog->setProperty("_museAndroidDialogFrame", true);
        dialog->setAttribute(Qt::WA_TranslucentBackground, true);
        dialog->setAutoFillBackground(false);

        QLayout* layout = dialog->layout();
        if (layout) {
            const QMargins m = layout->contentsMargins();
            layout->setContentsMargins(m.left() + kContentInset,
                                       m.top() + kContentInset + kTitleBarHeight,
                                       m.right() + kContentInset,
                                       m.bottom() + kContentInset);
        }

        AndroidDialogPanel* panel = new AndroidDialogPanel(dialog);
        panel->show();

        AndroidDialogTitleBar* bar = new AndroidDialogTitleBar(dialog, panel);
        bar->show();
        bar->raise();

        if (layout) {
            const QSize oldSize = dialog->size();
            QSize newSize(oldSize.width() + kContentInset * 2,
                          oldSize.height() + kContentInset * 2 + kTitleBarHeight);
            QRect target(QPoint(0, 0), newSize);
            if (QScreen* screen = dialog->screen()) {
                const QRect avail = screen->availableGeometry();
                newSize.setWidth(qMin(newSize.width(), avail.width()));
                newSize.setHeight(qMin(newSize.height(), avail.height()));
                target.setSize(newSize);
                // NOTE: on Android the dialog geometry may still be (0,0) before
                // it is shown, so always center it on the screen after resizing.
                target.moveCenter(avail.center());
                if (target.left() < avail.left()) {
                    target.moveLeft(avail.left());
                }
                if (target.top() < avail.top()) {
                    target.moveTop(avail.top());
                }
                if (target.right() > avail.right()) {
                    target.moveRight(avail.right());
                }
                if (target.bottom() > avail.bottom()) {
                    target.moveBottom(avail.bottom());
                }
                dialog->setGeometry(target);
            } else {
                dialog->resize(newSize);
            }
            bar->updateFrameGeometry();
            bar->raise();
        }
    }
};
}

void muse::ui::installAndroidDialogFrames()
{
    if (qApp && !qApp->property("_museAndroidDialogFrameFilter").toBool()) {
        qApp->setProperty("_museAndroidDialogFrameFilter", true);
        qApp->installEventFilter(new AndroidDialogFrameFilter(qApp));
    }
}

#else

void muse::ui::installAndroidDialogFrames()
{
}

#endif
