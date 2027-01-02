/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <string>
#include <vector>

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QPainterPath>
#include <QQuickPaintedItem>
#include <QTimer>
#include <QTouchEvent>
#include <qqmlintegration.h>

#include "async/asyncable.h"
#include "modularity/ioc.h"

#include "actions/iactionsdispatcher.h"
#include "audio/common/audiotypes.h"
#include "context/iglobalcontext.h"
#include "iinteractive.h"

#include "notation/iaudioclipwaveprovider.h"
#include "playback/iplaybackcontroller.h"
#include "notation/inotation_fwd.h"

namespace mu::notation {
class AudioClipCursorItem;

//! The audio clip attached to the score, drawn as a track of its own below it.
//!
//! Unlike the score, which lays its notes out by how much room each of them
//! needs, this track lays the score out by tick: a beat is as wide as a beat,
//! wherever it falls. That is what makes it cheap to draw - nothing at all is
//! asked of the score while the clip is being dragged - and it is what lets the
//! wave, the measures and the beats be read off one another: they are all placed
//! by the one sum.
//!
//! A new clip opens zoomed into its first eight seconds, and the track can be
//! zoomed into further: the wheel (or a pinch on a trackpad) zooms about
//! whatever is under the pointer, the buttons in the corner zoom about the
//! middle, and dragging the track with nothing held down slides the view along
//! the score. Holding Alt (Option) while dragging slides the clip itself
//! instead, which is the one gesture that changes the score, and so is the one
//! that asks to be meant.
//!
//! Dragging the clip only ever moves it, never shortens it: the part of it that
//! ends up before the beginning of the score, or past its end, is simply not
//! reached when the score is played back or exported, and comes back when the
//! clip is moved back over the score. A marker at either edge points out when
//! an end has been pushed out that way.
//!
//! Where the score has got to in being played is drawn as a line across the
//! track, at the tick the score is at, which is the same tick the cursor in the
//! score above is drawn at. The view follows it when it would otherwise be left
//! behind, so that zooming in does not mean losing sight of the playhead.
class AudioClipTrackView : public QQuickPaintedItem, public muse::Contextable, public muse::async::Asyncable
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool hasClip READ hasClip NOTIFY hasClipChanged)
    Q_PROPERTY(bool packAudioClipEnabled READ packAudioClipEnabled WRITE setPackAudioClipEnabled NOTIFY packAudioClipEnabledChanged)
    Q_PROPERTY(bool compressAudioClipEnabled READ compressAudioClipEnabled WRITE setCompressAudioClipEnabled NOTIFY compressAudioClipEnabledChanged)
    Q_PROPERTY(int zoomPercentage READ zoomPercentage NOTIFY zoomChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor clipColor READ clipColor WRITE setClipColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor waveColor READ waveColor WRITE setWaveColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor barLineColor READ barLineColor WRITE setBarLineColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor beatLineColor READ beatLineColor WRITE setBeatLineColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor markerColor READ markerColor WRITE setMarkerColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor labelColor READ labelColor WRITE setLabelColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor playbackCursorColor READ playbackCursorColor WRITE setPlaybackCursorColor NOTIFY appearanceChanged)

    muse::ContextInject<IAudioClipWaveProvider> waveProvider = { this };
    muse::ContextInject<context::IGlobalContext> globalContext = { this };
    muse::ContextInject<playback::IPlaybackController> playbackController = { this };
    muse::ContextInject<muse::actions::IActionsDispatcher> actionsDispatcher = { this };
    muse::ContextInject<muse::IInteractive> interactive = { this };

public:
    explicit AudioClipTrackView(QQuickItem* parent = nullptr);

    bool hasClip() const;

    //! Whether the accompaniment audio is saved inside the project file.
    bool packAudioClipEnabled() const;
    void setPackAudioClipEnabled(bool enabled);

    //! Whether the accompaniment is compressed when saved into the project file.
    bool compressAudioClipEnabled() const;
    void setCompressAudioClipEnabled(bool enabled);

    //! How much of the score the track has been zoomed into, 100 being all of it.
    int zoomPercentage() const;

    QColor backgroundColor() const;
    void setBackgroundColor(const QColor& color);
    QColor clipColor() const;
    void setClipColor(const QColor& color);
    QColor waveColor() const;
    void setWaveColor(const QColor& color);
    QColor barLineColor() const;
    void setBarLineColor(const QColor& color);
    QColor beatLineColor() const;
    void setBeatLineColor(const QColor& color);
    QColor markerColor() const;
    void setMarkerColor(const QColor& color);
    QColor labelColor() const;
    void setLabelColor(const QColor& color);
    QColor playbackCursorColor() const;
    void setPlaybackCursorColor(const QColor& color);

    void paint(QPainter* painter) override;

    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void zoomToFit();
    //! NOTE Bring the playhead back to the middle of the track and resume
    //! following it. After the user pans the waveform during playback the view
    //! deliberately stops following; this is the explicit way back.
    Q_INVOKABLE void returnToPlayhead();

    //! NOTE Pinching on a touch screen zooms the track about the point between
    //! the two fingers; one finger pans or picks the playhead, and holding it
    //! still picks the clip up.
    Q_INVOKABLE void pinchZoom(qreal x, qreal factor);

    Q_INVOKABLE void removeClip();
    Q_INVOKABLE void requestRemoveClip();
    Q_INVOKABLE void importAudio();
    //! NOTE Turning packing back on makes the project much larger and the first
    //! save slower, so ask for confirmation before changing it. Turning packing
    //! off on a clip with no original file on this device warns about losing the audio.
    Q_INVOKABLE void requestPackAudioClipEnabled(bool enabled);

signals:
    void hasClipChanged();
    void packAudioClipEnabledChanged();
    void compressAudioClipEnabledChanged();
    void zoomChanged();
    void appearanceChanged();

protected:
    void componentComplete() override;

    bool event(QEvent* event) override;
    void touchEvent(QTouchEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void wheelEvent(QWheelEvent* event) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;

private:
    enum class DragMode {
        None,
        //! The clip is being slid along the score, which changes the score.
        MoveClip,
        //! The view is being slid along the score, which changes nothing.
        PanView,
        //! The overview scrollbar at the bottom is being dragged.
        Overview
    };

    //! NOTE Everything the track draws is written down here, once, when the clip
    //! or the score changes. Nothing is asked of the score while the clip is being
    //! dragged, which is what keeps the drag up with the pointer.
    void rebuild();

    void applyZoom(double zoom, double anchorTick, double anchorRatio);
    void applyDefaultClipView();
    void setViewRange(int fromTick, int toTick);

    void zoomAt(double x, double factor);
    void scrollByPixels(double deltaPixels);

    bool overviewBarVisible() const;
    double overviewThumbLeft() const;
    double overviewThumbWidth() const;
    void beginOverviewDrag(double pressX);
    void updateOverviewDrag(double x);

    double contentSpan() const;
    double ticksPerPixel() const;

    double rulerHeight() const;
    double xForTick(double tick) const;
    double tickForX(double x) const;

    //! How far the clip swings, and how loud it is, between two of the track's
    //! ticks: `trough` comes back negative or nothing, the rest positive. The
    //! drag offset is taken out before the clip's own values are read.
    void envelopeBetween(int firstTick, int lastTick, int deltaTicks,
                         float& peak, float& trough, float& rms) const;

    void paintMarks(QPainter* painter, const std::vector<int>& ticks, size_t firstIndex, size_t lastIndex,
                    const QColor& color, double lineWidth, double inset,
                    Qt::PenStyle style = Qt::SolidLine) const;
    void paintBarNumbers(QPainter* painter) const;
    //! Read-only tempo marks: a measure shows its BPM only where it differs from
    //! the measure played before it (including the very first measure).
    void paintTempoMarks(QPainter* painter) const;
    //! Where the "+" that adds the measures still missing before the audio end sits.
    bool plusButtonCenter(int cellIndex, QPointF& center) const;
    int plusButtonAt(const QPointF& pos) const;
    void activatePlus(int cellIndex);
    void appendMeasuresToAudioEnd();
    void paintGridContent(QPainter* painter);
    void paintStaticContent(QPainter* painter);
    void ensureGridCache();
    void ensureWaveLayer();
    void buildWaveLayer(int baseDeltaTicks, bool overscan);
    void invalidateStatic();
    void invalidateStaticColors();
    void invalidateClipVisual();
    void paintOffScoreMarker(QPainter* painter, double x, bool pointingLeft) const;
    void paintViewOverview(QPainter* painter) const;
    void syncPlaybackCursorItem();

    void onPlayingChanged();
    void updatePlaybackCursorInterpolated();
    void syncPlaybackTick();
    void ensurePlaybackTickVisible(int tick);
    void beginMoveClip(double pressX);
    void onLongPress();

    //! Where the score is played from is moved to the tick asked for, which is
    //! how a place picked out on the track becomes the place play starts at.
    void seekToTick(int tick);

    //! Ticks on the track are played (unrolled) ticks; the project stores the
    //! clip position as a written score tick, so moving the clip converts back.
    int rawTickForPlayedTick(int tick) const;

    AudioClipWave m_wave;

    //! NOTE The tick the score runs over, with room either side of it for an end
    //! of the clip that has been pushed out, and the part of that which is in
    //! view: zooming and panning move the latter about inside the former.
    int m_scoreEndTick = 0;
    int m_contentFromTick = 0;
    int m_contentToTick = 0;
    int m_viewFromTick = 0;
    int m_viewToTick = 0;
    double m_zoom = 1.0;
    bool m_viewInitialised = false;
    //! NOTE Which audio file the view was last set up for. A clip that has just
    //! been imported (or replaced) gets the default zoomed-in view; the same clip
    //! being dragged keeps whatever view the user is working in.
    std::string m_clipSource;
    double m_clipTotalSec = 0.0;

    std::vector<int> m_barTicks;
    std::vector<int> m_barNumbers;
    std::vector<int> m_beatTicks;
    //! How many of the grid's measures are real score measures. The rest are
    //! the dimmed grid drawn on past the score to reach the end of the audio.
    size_t m_realMeasureCount = 0;
    size_t m_realBeatCount = 0;
    //! The tempo (BPM) effective at each real (played) measure, in the same
    //! played timeline order as m_barTicks/m_barNumbers, and the cells where it
    //! changes from the previous played measure.
    std::vector<double> m_barBpms;
    std::vector<int> m_bpmChangeCells;
    std::vector<double> m_bpmChangeValues;

    QColor m_backgroundColor = QColor(245, 245, 246);
    QColor m_clipColor = QColor(112, 175, 234);
    QColor m_waveColor = QColor(72, 113, 151);
    QColor m_barLineColor = QColor(58, 64, 84, 150);
    QColor m_beatLineColor = QColor(58, 64, 84, 55);
    QColor m_markerColor = QColor(224, 96, 96);
    QColor m_labelColor = QColor(28, 32, 48);
    QColor m_playbackCursorColor = QColor(76, 175, 80);

    DragMode m_dragMode = DragMode::None;
    //! NOTE What the pointer is over when the drag begins is what it stays under,
    //! and the track is laid out by tick, so following it costs no more than
    //! taking the tick under the pointer now and taking the one it was over then.
    double m_dragStartX = 0.0;
    double m_pressX = 0.0;
    double m_pressY = 0.0;
    bool m_pointerPressed = false;
    QTimer m_longPressTimer;
    QTimer m_notationRebuildTimer;
    bool m_plusPressed = false;
    int m_plusCell = -1;
    qint64 m_lastPlusActivationMs = 0;
    //! NOTE On a touch screen the first finger drives pan/seek/long-press, and
    //! a second finger turns the gesture into a pinch. Tracked here rather than
    //! in QML so that a single finger is never swallowed by a pinch overlay.
    bool m_touchDown = false;
    bool m_touchPinch = false;
    bool m_touchSuppressed = false;
    double m_pinchPrevDistance = 0.0;
    int m_dragStartViewFromTick = 0;
    int m_dragAnchorTick = 0;
    int m_dragDeltaTicks = 0;

    //! NOTE The wave is drawn once and kept, and only drawn again when something
    //! it depends on has changed: the playhead moves many times a second, and the
    //! wave does not, so it is not asked to keep up with it.
    bool m_waveDirty = true;
    //! NOTE The grid and bar numbers are painted into their own transparent
    //! layer so a clip dragged over the score only has to blit it instead of
    //! laying every line and number out again on every touch move.
    QImage m_gridCache;
    bool m_gridDirty = true;
    double m_gridCacheDpr = 0.0;
    //! NOTE The anti-aliased wave is rasterised into a picture of its own. While
    //! the clip is being dragged that picture is wider than the view by a screen
    //! either side, so moving the clip only slides the picture instead of
    //! rebuilding all 65536 envelope values every time the finger moves.
    QImage m_waveLayer;
    double m_waveLayerDpr = 0.0;
    double m_waveLayerLeft = 0.0;
    double m_waveLayerWidth = 0.0;
    int m_waveLayerBaseDeltaTicks = 0;
    bool m_waveLayerOverscan = false;
    double m_waveDataMax = 0.0;
    //! NOTE The whole track apart from the playhead is drawn into a picture
    //! once and then simply blitted. During a drag the same content is painted
    //! straight onto the canvas from the cached layers instead, which keeps the
    //! drag free of text, grid and wave-path work.
    QImage m_staticCache;
    bool m_staticDirty = true;
    double m_staticCacheDpr = 0.0;
    //! The playhead lives in a narrow child item. Moving it then repaints a
    //! strip a few pixels wide instead of the whole track thirty times a second.
    AudioClipCursorItem* m_cursorItem = nullptr;

    QTimer m_playbackCursorTimer;
    QElapsedTimer m_elapsedTimer;
    muse::audio::secs_t m_lastPlaybackPosition = 0.0;
    qint64 m_lastPlaybackPositionUpdateTimeNs = 0;
    int m_playbackTick = 0;
    //! NOTE The view is carried along with the playhead unless the view has been
    //! slid somewhere of its own accord, in which case it is left where it was
    //! put until playing starts again.
    bool m_followPlayback = true;
    //! NOTE The score's own cursor is only drawn while the score is being played,
    //! but this one is where the score is to be played from, which is worth
    //! knowing whether it is being played or not: it stays put on being stopped,
    //! and it is moved by picking a place out on the track.
    bool m_playbackCursorVisible = true;
};
}
