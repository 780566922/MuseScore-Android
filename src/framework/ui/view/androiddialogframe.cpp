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
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QImage>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QQuickWindow>
#include <QScreen>
#include <QWindow>

#include "translation.h"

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
    }

    void setBackdrop(const QImage& image, const QPointF& origin, qreal sx, qreal sy)
    {
        m_backdrop = image;
        m_backdropOrigin = origin;
        m_backdropScaleX = sx;
        m_backdropScaleY = sy;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QPalette pal = palette();
        const QRectF full(rect());

        // A widget dialog is a separate top-level window over a translucent
        // activity on Android: real transparent pixels would expose the desktop.
        // Paint a snapshot of the app window beneath instead, so the dialog can
        // have rounded corners and a soft shadow without any wallpaper leaking.
        bool paintedBackdrop = false;
        if (!m_backdrop.isNull()) {
            const QPoint globalTopLeft = mapToGlobal(QPoint(0, 0));
            const QRectF src((globalTopLeft.x() - m_backdropOrigin.x()) * m_backdropScaleX,
                             (globalTopLeft.y() - m_backdropOrigin.y()) * m_backdropScaleY,
                             width() * m_backdropScaleX,
                             height() * m_backdropScaleY);
            const QRectF bounds(0, 0, m_backdrop.width(), m_backdrop.height());
            if (bounds.adjusted(-1, -1, 1, 1).contains(src)) {
                p.drawImage(full, m_backdrop, src);
                paintedBackdrop = true;
            }
        }
        if (!paintedBackdrop) {
            p.fillRect(rect(), pal.color(QPalette::Window));
        }

        const QRectF panelRect = full.adjusted(kFrameMargin + 0.5, kFrameMargin + 0.5,
                                               -kFrameMargin - 0.5, -kFrameMargin - 0.5);

        // Soft drop shadow spread over the frame margin, composited onto the
        // opaque backdrop snapshot.
        constexpr int kShadowRadius = 12;
        constexpr qreal kShadowOffsetY = 2.0;
        constexpr int kShadowSteps = 8;
        for (int i = kShadowSteps; i >= 1; --i) {
            const qreal spread = qreal(i) / kShadowSteps * kShadowRadius;
            const int alpha = int(6.0 * (1.0 - qreal(i - 1) / kShadowSteps) + 2.5);
            QPainterPath shadow;
            shadow.addRoundedRect(panelRect.adjusted(-spread, -spread + kShadowOffsetY,
                                                     spread, spread + kShadowOffsetY),
                                  kPanelRadius + spread, kPanelRadius + spread);
            p.fillPath(shadow, QColor(0, 0, 0, alpha));
        }

        QPainterPath path;
        path.addRoundedRect(panelRect, kPanelRadius, kPanelRadius);
        p.fillPath(path, pal.color(QPalette::Window));

        QColor border = pal.color(QPalette::Mid);
        border.setAlpha(130);
        p.setPen(QPen(border, 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }

private:
    QImage m_backdrop;
    QPointF m_backdropOrigin;
    qreal m_backdropScaleX = 1.0;
    qreal m_backdropScaleY = 1.0;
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
            m_panel->setGeometry(m_dialog->rect());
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
    static void translateStandardButtons(QDialog* dialog)
    {
        struct Entry {
            QDialogButtonBox::StandardButton button;
            const char* source;
        };
        static const Entry entries[] = {
            { QDialogButtonBox::Ok, "OK" },
            { QDialogButtonBox::Cancel, "Cancel" },
            { QDialogButtonBox::Apply, "Apply" },
            { QDialogButtonBox::Close, "Close" },
            { QDialogButtonBox::Yes, "Yes" },
            { QDialogButtonBox::No, "No" },
            { QDialogButtonBox::Save, "Save" },
            { QDialogButtonBox::Reset, "Reset" },
            { QDialogButtonBox::Help, "Help" },
            { QDialogButtonBox::Discard, "Discard" },
        };
        const auto boxes = dialog->findChildren<QDialogButtonBox*>();
        for (QDialogButtonBox* box : boxes) {
            for (const Entry& e : entries) {
                if (QPushButton* button = box->button(e.button)) {
                    button->setText(muse::qtrc("global", e.source));
                }
            }
        }
    }

    static void decorate(QDialog* dialog)
    {
        dialog->setProperty("_museAndroidDialogFrame", true);
        // The panel paints an opaque snapshot of the app window as its backdrop,
        // so the dialog window itself can be translucent for antialiased rounded
        // corners and shadow without exposing the desktop.
        dialog->setAttribute(Qt::WA_TranslucentBackground, true);
        dialog->setAutoFillBackground(false);
        translateStandardButtons(dialog);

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

        {
            QWindow* mainWin = nullptr;
            qreal bestArea = 0;
            const auto windows = QGuiApplication::topLevelWindows();
            for (QWindow* w : windows) {
                if (!w || !w->isVisible() || w == dialog->windowHandle()) {
                    continue;
                }
                QQuickWindow* qw = qobject_cast<QQuickWindow*>(w);
                if (!qw) {
                    continue;
                }
                const qreal area = qreal(w->width()) * w->height();
                if (area > bestArea) {
                    bestArea = area;
                    mainWin = w;
                }
            }
            if (QQuickWindow* qw = qobject_cast<QQuickWindow*>(mainWin)) {
                const QImage image = qw->grabWindow();
                if (!image.isNull() && qw->width() > 0 && qw->height() > 0) {
                    panel->setBackdrop(image, qw->mapToGlobal(QPointF(0, 0)),
                                       qreal(image.width()) / qw->width(),
                                       qreal(image.height()) / qw->height());
                }
            }
        }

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
