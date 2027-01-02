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

#include "audiocliptrackview.h"

#include <algorithm>
#include <cmath>

#include <QHoverEvent>
#include <QDateTime>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QQuickWindow>
#include <QSGFlatColorMaterial>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QWheelEvent>
#include <QtGui/qevent.h>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

#include "engraving/dom/measure.h"
#include "engraving/dom/repeatlist.h"
#include "engraving/dom/tempo.h"
#include "engraving/dom/score.h"
#include "engraving/types/constants.h"
#include "engraving/types/fraction.h"

#include "context/iplaybackstate.h"
#include "notation/imasternotation.h"
#include "notation/inotation.h"
#include "notation/inotationplayback.h"
#include "notation/inotationinteraction.h"
#include "notation/inotationelements.h" // IWYU pragma: keep
#include "translation.h"

using namespace mu;
using namespace mu::notation;
using namespace mu::engraving;

//! How much of the clip one drawn value of the wave stands for. Far more are
//! asked for than there are pixels to draw them on, so that a peak is never
//! smoothed away; the envelope hands back fewer when the clip holds fewer.
//! NOTE Tablets paint this track with the CPU: enough values for every pixel
//! of a phone-sized panel, but far fewer than the desktop envelope is built
//! from, so rebuilding the wave after zooming or dragging stays quick.
static constexpr size_t CLIP_WAVE_BUCKETS = 65536;

//! How many ticks a whole note is worth, and the shortest beat that is drawn.
static constexpr int TICKS_PER_WHOLE_NOTE = Constants::DIVISION * 4;
static constexpr int MIN_TICKS_PER_BEAT = Constants::DIVISION / 4;

//! The least of the score that can be zoomed into, and the most of it that a
//! turn of the wheel or the buttons zooms by.
static constexpr int MIN_ZOOMED_TICKS = Constants::DIVISION * 2;
static constexpr double ZOOM_STEP = 1.5;

//! New clips open zoomed into their first eight seconds, the way the desktop
//! audio player does: that is enough to see the attacks against the first few
//! measures and line the clip up without zooming in first. A clip shorter than
//! that is shown whole.
static constexpr double DEFAULT_AUDIO_VIEW_SECONDS = 8.0;

//! The playhead is a narrow child item of its own. It is a plain scene-graph
//! item with a flat-coloured geometry node rather than a QQuickPaintedItem:
//! moving a line across the waveform at display refresh rate should only
//! update a transform/geometry, not paint and upload a texture every frame.
static constexpr double CURSOR_ITEM_WIDTH = 14.0;

namespace mu::notation {
class AudioClipCursorItem : public QQuickItem
{
public:
    explicit AudioClipCursorItem(QQuickItem* parent)
        : QQuickItem(parent)
    {
        setAcceptedMouseButtons(Qt::NoButton);
        setAcceptHoverEvents(false);
        setAcceptTouchEvents(false);
        setFlag(QQuickItem::ItemHasContents, true);
        setVisible(false);
    }

    void setCursorColor(const QColor& color)
    {
        if (m_color == color) {
            return;
        }
        m_color = color;
        update();
    }

    QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override
    {
        if (width() <= 0.0 || height() <= 0.0 || m_color.alpha() == 0) {
            delete oldNode;
            return nullptr;
        }

        QSGGeometryNode* node = static_cast<QSGGeometryNode*>(oldNode);
        if (!node) {
            node = new QSGGeometryNode;
            QSGGeometry* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 9);
            geometry->setDrawingMode(QSGGeometry::DrawTriangles);
            geometry->setLineWidth(1.0f);
            node->setGeometry(geometry);
            node->setFlag(QSGNode::OwnsGeometry);
            QSGFlatColorMaterial* material = new QSGFlatColorMaterial;
            node->setMaterial(material);
            node->setFlag(QSGNode::OwnsMaterial);
        }

        const float w = float(width());
        const float h = float(height());
        const float cx = w * 0.5f;
        const float halfBar = 0.85f;
        const float headHalf = 4.0f;
        const float headHeight = 5.6f;

        QSGGeometry::Point2D* v = node->geometry()->vertexDataAsPoint2D();
        // Playhead bar.
        v[0].set(cx - halfBar, 0.0f);
        v[1].set(cx + halfBar, 0.0f);
        v[2].set(cx - halfBar, h);
        v[3].set(cx + halfBar, 0.0f);
        v[4].set(cx + halfBar, h);
        v[5].set(cx - halfBar, h);
        // Little downward-pointing head at the top.
        v[6].set(cx - headHalf, 0.0f);
        v[7].set(cx + headHalf, 0.0f);
        v[8].set(cx, headHeight);

        QSGFlatColorMaterial* material = static_cast<QSGFlatColorMaterial*>(node->material());
        material->setColor(m_color);

        node->geometry()->markVertexDataDirty();
        node->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        return node;
    }

private:
    QColor m_color = QColor(76, 175, 80);
};
}

AudioClipTrackView::AudioClipTrackView(QQuickItem* parent)
    : QQuickPaintedItem(parent), muse::Contextable(muse::iocCtxForQmlObject(this))
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setAcceptTouchEvents(true);
    setFillColor(Qt::transparent);
    setClip(true);

    m_cursorItem = new AudioClipCursorItem(this);
    m_cursorItem->setWidth(CURSOR_ITEM_WIDTH);
    m_cursorItem->setHeight(height());
    m_cursorItem->setZ(1.0);

#ifdef Q_OS_ANDROID
    // The waveform cursor is only a visual alignment aid. Keep it at ~30 fps so
    // it does not force extra full-scene frames on 120/144 Hz displays (the score
    // cursor itself runs at ~43 fps), which doubled playback CPU usage before.
    m_playbackCursorTimer.setInterval(33);
#else
    m_playbackCursorTimer.setInterval(23); // ~43 fps, as the score's own cursor
#endif
    connect(&m_playbackCursorTimer, &QTimer::timeout, this, &AudioClipTrackView::updatePlaybackCursorInterpolated);

    //! NOTE Touch has no Alt key: holding a finger down on the clip for a
    //! moment puts it into the same move mode as Alt-dragging with a mouse.
    m_longPressTimer.setSingleShot(true);
    m_longPressTimer.setInterval(550);
    connect(&m_longPressTimer, &QTimer::timeout, this, &AudioClipTrackView::onLongPress);

    m_notationRebuildTimer.setSingleShot(true);
    m_notationRebuildTimer.setInterval(100);
    connect(&m_notationRebuildTimer, &QTimer::timeout, this, &AudioClipTrackView::rebuild);
}

void AudioClipTrackView::componentComplete()
{
    QQuickPaintedItem::componentComplete();

    if (globalContext()) {
        auto subscribeNotation = [this]() {
            if (INotationPtr notation = globalContext()->currentNotation()) {
                notation->notationChanged().onNotify(this, [this]() {
                    m_notationRebuildTimer.start();
                }, Asyncable::Mode::SetReplace);
            }
        };

        subscribeNotation();

        globalContext()->currentNotationChanged().onNotify(this, [this, subscribeNotation]() {
            m_notationRebuildTimer.stop();
            m_viewInitialised = false;
            m_clipSource.clear();
            m_clipTotalSec = 0.0;
            subscribeNotation();
            rebuild();
        });

        if (auto state = globalContext()->playbackState()) {
            state->playbackPositionChanged().onReceive(this, [this](const muse::audio::secs_t secs) {
                const double nowNs = m_elapsedTimer.nsecsElapsed();
                const double expectedSecs = m_lastPlaybackPosition
                                            + (nowNs - m_lastPlaybackPositionUpdateTimeNs) / 1e9;
                const bool jumpedWhilePlaying = m_playbackCursorTimer.isActive()
                                                && std::abs(secs - expectedSecs) > 0.25;

                m_lastPlaybackPosition = secs;
                m_lastPlaybackPositionUpdateTimeNs = nowNs;

                //! NOTE Nothing is carrying the playhead along by the clock while
                //! the score is stopped, so a seek from anywhere else - the score
                //! above, or this track - is taken as it comes.
                if (!m_playbackCursorTimer.isActive()) {
                    syncPlaybackTick();
                    //! NOTE A rewind or another seek while stopped changes the
                    //! tick without the timer running, so the line has to be
                    //! repainted and, if it left the view, scrolled back into
                    //! sight right away rather than waiting for a play.
                    m_followPlayback = true;
                    ensurePlaybackTickVisible(m_playbackTick);
                    syncPlaybackCursorItem();
                } else if (jumpedWhilePlaying) {
                    //! NOTE Tapping a measure in the score while playing is also
                    //! a jump rather than normal playback progress. Resume
                    //! following the playhead there, just like clicking a bar in
                    //! the track does, instead of leaving the panned view stuck.
                    m_followPlayback = true;
                    syncPlaybackTick();
                    ensurePlaybackTickVisible(m_playbackTick);
                    syncPlaybackCursorItem();
                }
            }, Asyncable::Mode::SetReplace);

            state->playbackStatusChanged().onReceive(this, [this](const muse::audio::PlaybackStatus) {
                onPlayingChanged();
            }, Asyncable::Mode::SetReplace);
        }
    }

    if (waveProvider()) {
        waveProvider()->clipWaveChanged().onNotify(this, [this]() {
            emit packAudioClipEnabledChanged();
            emit compressAudioClipEnabledChanged();
            rebuild();
        });
        waveProvider()->packAudioClipChanged().onNotify(this, [this]() {
            emit packAudioClipEnabledChanged();
        });
        waveProvider()->compressAudioClipChanged().onNotify(this, [this]() {
            emit compressAudioClipEnabledChanged();
        });
    }

    rebuild();
}

void AudioClipTrackView::rebuild()
{
    m_wave = AudioClipWave();
    m_barTicks.clear();
    m_barNumbers.clear();
    m_beatTicks.clear();
    m_barBpms.clear();
    m_bpmChangeCells.clear();
    m_bpmChangeValues.clear();
    m_realMeasureCount = 0;
    m_realBeatCount = 0;
    m_dragMode = DragMode::None;
    m_dragDeltaTicks = 0;
    m_longPressTimer.stop();
    m_pointerPressed = false;
    m_touchDown = false;
    m_touchPinch = false;
    m_touchSuppressed = false;
    m_pinchPrevDistance = 0.0;
    m_plusPressed = false;
    m_plusCell = -1;

    if (waveProvider()) {
        m_wave = waveProvider()->clipWave(CLIP_WAVE_BUCKETS);
    }

    m_waveDataMax = 0.0;
    for (const float value : m_wave.peaks) {
        m_waveDataMax = std::max(m_waveDataMax, std::abs(double(value)));
    }
    for (const float value : m_wave.troughs) {
        m_waveDataMax = std::max(m_waveDataMax, std::abs(double(value)));
    }

    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const Score* score = notation && notation->elements() ? notation->elements()->msScore() : nullptr;
    const INotationPlaybackPtr playback = notation && notation->masterNotation()
                                          ? notation->masterNotation()->playback()
                                          : nullptr;
    const Measure* lastMeasure = score ? score->lastMeasureMM() : nullptr;

    m_scoreEndTick = lastMeasure ? lastMeasure->endTick().ticks() : 0;

    //! NOTE The track is laid out on the same unrolled timeline that is played:
    //! a repeated measure appears once for every pass, with its own number, so
    //! after measure 9 the grid can read 2 again instead of marching on to 10.
    //! Nothing is asked of the score while the clip is dragged, which is what
    //! keeps the drag up with the pointer.
    if (score) {
        const bool expandRepeats = playback ? playback->isPlayRepeatsEnabled() : true;
        const RepeatList& repeatList = score->repeatList(expandRepeats);

        int playedEndTick = 0;
        int lastTicksPerBeat = Constants::DIVISION;
        for (const RepeatSegment* segment : repeatList) {
            int utick = segment->utick;
            for (const Measure* measure : segment->measureList()) {
                int measureTicks = measure->ticks().ticks();
                if (measureTicks <= 0) {
                    measureTicks = measure->endTick().ticks() - measure->tick().ticks();
                }

                const int from = utick;
                const int to = utick + measureTicks;
                utick = to;

                m_barTicks.push_back(from);
                m_barNumbers.push_back(measure->no() + 1);
                m_barBpms.push_back(score->tempo(measure->tick()).val * 60.0);

                //! NOTE A beat is a beat of the time signature: an eighth in 6/8,
                //! say, and a quarter in 4/4. A measure that has not been given one
                //! is drawn in quarters, the way it is read.
                const Fraction timeSig = measure->timesig();
                const int ticksPerBeat = timeSig.denominator() > 1
                                         ? std::max(TICKS_PER_WHOLE_NOTE / timeSig.denominator(), MIN_TICKS_PER_BEAT)
                                         : Constants::DIVISION;

                for (int beat = from + ticksPerBeat; beat < to; beat += ticksPerBeat) {
                    m_beatTicks.push_back(beat);
                }
                lastTicksPerBeat = ticksPerBeat;
            }

            playedEndTick = std::max(playedEndTick, utick);
        }

        if (playedEndTick > 0) {
            m_scoreEndTick = playedEndTick;
        }

        m_realMeasureCount = m_barNumbers.size();
        m_realBeatCount = m_beatTicks.size();

        //! NOTE Remember where the tempo changes along the played measures. The
        //! first measure always carries its effective BPM (120 if the score has no
        //! tempo mark); after that a label only appears where the value actually
        //! changes - e.g. 80 on measure 1, then 100 on measure 10.
        double previousBpm = -1.0;
        for (size_t index = 0; index < m_realMeasureCount && index < m_barBpms.size(); ++index) {
            const double bpm = m_barBpms[index];
            if (previousBpm < 0.0 || std::abs(bpm - previousBpm) > 0.05) {
                m_bpmChangeCells.push_back(int(index));
                m_bpmChangeValues.push_back(bpm);
                previousBpm = bpm;
            }
        }

        // The end of the played score is drawn as a bar line too, but it is a
        // boundary, not another bar, so it gets no bar number.
        if (!m_barTicks.empty()) {
            m_barTicks.push_back(m_scoreEndTick);
        }

        //! NOTE The audio is laid out on the same beat grid as the score. Where
        //! it runs past the last measure the grid keeps going at the last
        //! measure's tempo, dimmed, so the end of the audio is still readable as
        //! measures and can be filled in with one press of "+".
        const int clipEnd = m_wave.isValid() ? m_wave.endTick : 0;
        if (clipEnd > m_scoreEndTick && m_realMeasureCount > 0) {
            int measureTicks = m_barTicks[m_realMeasureCount] - m_barTicks[m_realMeasureCount - 1];
            if (measureTicks <= 0) {
                measureTicks = TICKS_PER_WHOLE_NOTE;
            }

            const long long rawVirtualCount = (static_cast<long long>(clipEnd) - m_scoreEndTick
                                               + measureTicks - 1) / measureTicks;
            const int virtualCount = int(std::min<long long>(rawVirtualCount, 10000));
            if (virtualCount > 0) {
                // The boundary becomes the start of the first extra cell.
                m_barTicks.pop_back();
                int lastNumber = m_barNumbers.empty() ? 0 : m_barNumbers.back();
                for (int extra = 0; extra < virtualCount; ++extra) {
                    const int from = m_scoreEndTick + extra * measureTicks;
                    const int to = from + measureTicks;
                    m_barTicks.push_back(from);
                    m_barNumbers.push_back(++lastNumber);
                    for (int beat = from + lastTicksPerBeat; beat < to; beat += lastTicksPerBeat) {
                        m_beatTicks.push_back(beat);
                    }
                }
                m_barTicks.push_back(m_scoreEndTick + virtualCount * measureTicks);
            }
        }
    }

    const int clipStart = m_wave.isValid() ? m_wave.startTick : 0;
    const int clipEnd = m_wave.isValid() ? m_wave.endTick : 0;

    //! NOTE The whole score is the track's content, and so is whatever of the
    //! clip has been dragged past either end of it, so that an end pushed out can
    //! be seen to have gone, and dragged back.
    m_contentFromTick = std::min(0, clipStart);
    m_contentToTick = std::max(m_scoreEndTick, clipEnd);
    if (!m_barTicks.empty()) {
        m_contentToTick = std::max(m_contentToTick, m_barTicks.back());
    }

    if (m_contentToTick <= m_contentFromTick) {
        m_contentToTick = m_contentFromTick + Constants::DIVISION * 4;
    }

    //! NOTE Zooming is kept across a rebuild - the clip being moved, or the score
    //! being edited, does not throw away where the track had been zoomed to - and
    //! it is the middle of what was in view that is held still. A newly loaded or
    //! replaced clip is the exception: it is opened at the default zoomed-in view
    //! around the first eight seconds so the clip can be lined up straight away.
    if (!m_wave.isValid()) {
        //! NOTE Forgetting the previous clip here means importing the same audio
        //! again starts from the default first-eight-seconds view instead of
        //! inheriting wherever the removed clip had last been panned or zoomed.
        m_viewInitialised = false;
        m_clipSource.clear();
        m_clipTotalSec = 0.0;
    }

    const bool firstTime = !m_viewInitialised;
    const std::string clipSource = m_wave.isValid() ? m_wave.sourceName : std::string();
    const bool newClip = m_wave.isValid() && (firstTime
                                             || clipSource != m_clipSource
                                             || std::abs(m_wave.totalSec - m_clipTotalSec) > 0.01);

    m_clipSource = clipSource;
    m_clipTotalSec = m_wave.isValid() ? m_wave.totalSec : 0.0;
    m_viewInitialised = true;

    if (newClip) {
        applyDefaultClipView();
    } else if (firstTime) {
        applyZoom(1.0, double(m_contentFromTick + m_contentToTick) * 0.5, 0.5);
    } else if (m_viewToTick > m_viewFromTick) {
        //! NOTE Keep the same stretch of score in view rather than the same
        //! zoom percentage: the content span grows when the clip is dragged
        //! past either end of the score, and holding the percentage would zoom
        //! the whole view out from under the user mid-adjustment.
        setViewRange(m_viewFromTick, m_viewToTick);
    } else {
        const double middle = double(m_contentFromTick + m_contentToTick) * 0.5;
        applyZoom(m_zoom, middle, 0.5);
    }

    invalidateStatic();

    syncPlaybackTick();
    syncPlaybackCursorItem();

    emit hasClipChanged();
    update();
}

bool AudioClipTrackView::packAudioClipEnabled() const
{
    return waveProvider() ? waveProvider()->packAudioClip() : true;
}

void AudioClipTrackView::setPackAudioClipEnabled(bool enabled)
{
    if (packAudioClipEnabled() == enabled) {
        return;
    }

    if (waveProvider()) {
        waveProvider()->setPackAudioClip(enabled);
    }
    emit packAudioClipEnabledChanged();
}

bool AudioClipTrackView::compressAudioClipEnabled() const
{
    return waveProvider() ? waveProvider()->compressAudioClip() : true;
}

void AudioClipTrackView::setCompressAudioClipEnabled(bool enabled)
{
    if (compressAudioClipEnabled() == enabled) {
        return;
    }

    if (waveProvider()) {
        waveProvider()->setCompressAudioClip(enabled);
    }
    emit compressAudioClipEnabledChanged();
}

void AudioClipTrackView::requestPackAudioClipEnabled(bool enabled)
{
    if (packAudioClipEnabled() == enabled) {
        return;
    }

    if (!enabled) {
        if (!waveProvider() || waveProvider()->audioClipHasSourcePath()) {
            setPackAudioClipEnabled(false);
            return;
        }

        const std::string title = muse::trc("notation", "将音频保存到工程文件里");
        const std::string text = muse::trc("notation",
                                           "当前伴奏没有本机原音频文件（来自工程内嵌或 Guitar Pro 文件）。关闭后，工程文件将不再保存伴奏，下次打开这个工程会没有伴奏。\n\n确定要关闭吗？");

        if (interactive()) {
            interactive()->question(title, text, {
                muse::IInteractive::Button::Yes, muse::IInteractive::Button::No
            }, muse::IInteractive::Button::No)
            .onResolve(this, [this](const muse::IInteractive::Result& res) {
                if (res.isButton(muse::IInteractive::Button::Yes)) {
                    setPackAudioClipEnabled(false);
                }
            });
            return;
        }

        setPackAudioClipEnabled(false);
        return;
    }

    const std::string title = muse::trc("notation", "将音频保存到工程文件里");
    const std::string text = muse::trc("notation",
                                       "开启后，伴奏音频会保存进工程文件，工程文件体积会明显增大（可能达到十几 MB 甚至更大），首次保存也可能比关闭时慢一些。\n\n确定要开启吗？");

    if (interactive()) {
        interactive()->question(title, text, {
            muse::IInteractive::Button::Yes, muse::IInteractive::Button::No
        }, muse::IInteractive::Button::No)
        .onResolve(this, [this](const muse::IInteractive::Result& res) {
            if (res.isButton(muse::IInteractive::Button::Yes)) {
                setPackAudioClipEnabled(true);
            }
        });
        return;
    }

    setPackAudioClipEnabled(true);
}

bool AudioClipTrackView::hasClip() const
{
    return m_wave.isValid();
}

int AudioClipTrackView::zoomPercentage() const
{
    return int(std::lround(m_zoom * 100.0));
}

double AudioClipTrackView::contentSpan() const
{
    return double(m_contentToTick - m_contentFromTick);
}

double AudioClipTrackView::ticksPerPixel() const
{
    if (width() <= 0.0) {
        return 0.0;
    }

    return double(m_viewToTick - m_viewFromTick) / double(width());
}

double AudioClipTrackView::rulerHeight() const
{
    if (height() < 40.0) {
        return 0.0;
    }

    return std::clamp(height() * 0.085, 18.0, 26.0);
}

double AudioClipTrackView::xForTick(double tick) const
{
    const double span = double(m_viewToTick - m_viewFromTick);
    if (span <= 0.0) {
        return 0.0;
    }

    return (tick - double(m_viewFromTick)) / span * double(width());
}

double AudioClipTrackView::tickForX(double x) const
{
    return double(m_viewFromTick) + x * ticksPerPixel();
}

void AudioClipTrackView::setViewRange(int fromTick, int toTick)
{
    const double span = contentSpan();
    if (span <= 0.0) {
        return;
    }

    //! NOTE The view is never made narrower than a couple of beats, where there
    //! would be nothing left to read, nor wider than the score, where there would
    //! be nothing to gain, and it is never slid off either end of it.
    const double minSpan = std::min(span, double(MIN_ZOOMED_TICKS));
    const double viewSpan = std::clamp(double(toTick - fromTick), minSpan, span);
    const double from = std::clamp(double(fromTick), double(m_contentFromTick), double(m_contentToTick) - viewSpan);

    const int newFrom = int(std::lround(from));
    const int newTo = int(std::lround(from + viewSpan));

    if (newFrom == m_viewFromTick && newTo == m_viewToTick) {
        return;
    }

    m_viewFromTick = newFrom;
    m_viewToTick = newTo;

    const double newZoom = span / viewSpan;
    const bool zoomChangedNow = std::abs(newZoom - m_zoom) > 0.001;

    m_zoom = newZoom;
    invalidateStatic();

    if (zoomChangedNow) {
        emit zoomChanged();
    }

    syncPlaybackCursorItem();
    update();
}

void AudioClipTrackView::applyZoom(double zoom, double anchorTick, double anchorRatio)
{
    const double span = contentSpan();
    if (span <= 0.0) {
        return;
    }

    const double minSpan = std::min(span, double(MIN_ZOOMED_TICKS));
    const double viewSpan = std::clamp(span / std::max(zoom, 0.0001), minSpan, span);
    const double ratio = std::clamp(anchorRatio, 0.0, 1.0);
    const double from = anchorTick - ratio * viewSpan;

    setViewRange(int(std::lround(from)), int(std::lround(from + viewSpan)));
}

void AudioClipTrackView::applyDefaultClipView()
{
    if (!m_wave.isValid()) {
        zoomToFit();
        return;
    }

    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const INotationPlaybackPtr playback = notation && notation->masterNotation()
                                          ? notation->masterNotation()->playback()
                                          : nullptr;
    if (!playback) {
        zoomToFit();
        return;
    }

    //! NOTE The default view starts where the score begins, or where the clip
    //! begins if it has been placed after the first measure. Eight seconds of
    //! played time are shown from there, converted on the same unrolled
    //! timeline the grid uses so the span is right at any tempo and through
    //! repeats too.
    const int fromTick = std::max(0, m_wave.startTick);
    if (m_wave.totalSec <= DEFAULT_AUDIO_VIEW_SECONDS + 0.01) {
        const int toTick = std::max(fromTick + 1, m_wave.endTick);
        if (toTick > fromTick) {
            setViewRange(fromTick, toTick);
            return;
        }
        zoomToFit();
        return;
    }

    const int anchorTick = std::clamp(fromTick, 0, std::max(0, m_scoreEndTick));
    const double anchorSec = playback->playedTickToSec(anchorTick);
    const int anchorToTick = playback->secToPlayedTick(anchorSec + DEFAULT_AUDIO_VIEW_SECONDS);
    const int viewSpan = std::max(1, anchorToTick - anchorTick);
    const int toTick = fromTick + viewSpan;
    setViewRange(fromTick, toTick);
}

void AudioClipTrackView::zoomAt(double x, double factor)
{
    //! NOTE Whatever is under the pointer - or under the middle of the track, for
    //! the buttons - stays under it, which is the one thing that makes a zoom in
    //! or out by the wheel something that can be aimed.
    applyZoom(m_zoom * factor, tickForX(x), x / std::max(width(), 1.0));
}

void AudioClipTrackView::scrollByPixels(double deltaPixels)
{
    const double deltaTicks = deltaPixels * ticksPerPixel();

    if (deltaTicks == 0.0) {
        return;
    }

    setViewRange(int(std::lround(double(m_viewFromTick) + deltaTicks)),
                 int(std::lround(double(m_viewToTick) + deltaTicks)));
}

void AudioClipTrackView::zoomIn()
{
    zoomAt(width() * 0.5, ZOOM_STEP);
}

void AudioClipTrackView::zoomOut()
{
    zoomAt(width() * 0.5, 1.0 / ZOOM_STEP);
}

void AudioClipTrackView::zoomToFit()
{
    setViewRange(m_contentFromTick, m_contentToTick);
}

void AudioClipTrackView::pinchZoom(qreal x, qreal factor)
{
    if (!m_wave.isValid() || width() <= 0.0 || factor <= 0.0) {
        return;
    }

    m_followPlayback = false;
    zoomAt(std::clamp(double(x), 0.0, double(width())), double(factor));
}

void AudioClipTrackView::beginMoveClip(double pressX)
{
    m_dragMode = DragMode::MoveClip;
    m_dragAnchorTick = int(std::lround(tickForX(pressX)));
    m_dragDeltaTicks = 0;
    m_followPlayback = false;
    setCursor(Qt::ClosedHandCursor);
    invalidateClipVisual();
    update();
}

void AudioClipTrackView::onLongPress()
{
    if (!m_pointerPressed || m_dragMode != DragMode::None || !m_wave.isValid()) {
        return;
    }

    //! NOTE Only a press on the clip itself picks it up; holding a finger on the
    //! empty part of the track does nothing.
    const double clipFromX = xForTick(m_wave.startTick);
    const double clipToX = xForTick(m_wave.endTick);
    if (m_pressX < clipFromX - 12.0 || m_pressX > clipToX + 12.0) {
        return;
    }

    beginMoveClip(m_pressX);
}

void AudioClipTrackView::envelopeBetween(int firstTick, int lastTick, int deltaTicks,
                                         float& peak, float& trough, float& rms) const
{
    const int span = m_wave.endTick - m_wave.startTick;
    if (span <= 0 || m_wave.peaks.empty()) {
        return;
    }

    //! NOTE The clip is drawn where the drag has put it, but its values are
    //! still read off the clip itself, so the drag is taken back out first.
    const double from = double(firstTick - deltaTicks - m_wave.startTick) / double(span);
    const double to = double(lastTick - deltaTicks - m_wave.startTick) / double(span);

    const size_t count = m_wave.peaks.size();
    const size_t first = std::clamp(size_t(std::floor(from * double(count))), size_t(0), count - 1);
    const size_t last = std::clamp(size_t(std::ceil(to * double(count))), first + 1, count);

    double sumOfSquares = 0.0;
    size_t values = 0;

    for (size_t index = first; index < last; ++index) {
        peak = std::max(peak, m_wave.peaks[index]);

        if (index < m_wave.troughs.size()) {
            trough = std::min(trough, m_wave.troughs[index]);
        }

        //! NOTE Loudness is not a greatest-of, the way a swing is: however many
        //! stretches of the clip one pixel of the track stands for, it is as loud
        //! as the square mean of them all.
        if (index < m_wave.rmses.size()) {
            sumOfSquares += double(m_wave.rmses[index]) * double(m_wave.rmses[index]);
            ++values;
        }
    }

    rms = values > 0 ? float(std::sqrt(sumOfSquares / double(values))) : 0.f;
}

void AudioClipTrackView::invalidateStatic()
{
    m_waveDirty = true;
    m_gridDirty = true;
    m_staticDirty = true;
}

void AudioClipTrackView::invalidateStaticColors()
{
    m_waveDirty = true;
    m_gridDirty = true;
    m_staticDirty = true;
}

void AudioClipTrackView::invalidateClipVisual()
{
    //! NOTE The grid and bar numbers do not depend on where the clip sits, so
    //! resetting or finishing a drag only leaves the wave layer and the
    //! composed picture to be made again.
    m_waveDirty = true;
    m_staticDirty = true;
}

void AudioClipTrackView::paint(QPainter* painter)
{
    if (width() <= 0.0 || height() <= 0.0) {
        return;
    }

    if (m_dragMode == DragMode::MoveClip) {
        //! NOTE While the clip is being dragged everything is painted straight
        //! from the cached grid and wave pictures, without making another
        //! picture of the whole track on every touch move.
        painter->save();
        paintStaticContent(painter);
        painter->restore();
        return;
    }

    const double dpr = window() ? std::max(1.0, window()->devicePixelRatio()) : 1.0;
    const QSize pixelSize(qMax(1, int(std::ceil(width() * dpr))),
                          qMax(1, int(std::ceil(height() * dpr))));

    if (m_staticDirty || m_staticCache.size() != pixelSize || std::abs(m_staticCacheDpr - dpr) > 0.001) {
        m_staticCache = QImage(pixelSize, QImage::Format_ARGB32_Premultiplied);
        m_staticCache.fill(Qt::transparent);
        m_staticCacheDpr = dpr;

        QPainter cachePainter(&m_staticCache);
        cachePainter.scale(dpr, dpr);
        paintStaticContent(&cachePainter);
        m_staticDirty = false;
    }

    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->drawImage(QRectF(0.0, 0.0, width(), height()), m_staticCache);
}

void AudioClipTrackView::ensureGridCache()
{
    const double dpr = window() ? std::max(1.0, window()->devicePixelRatio()) : 1.0;
    const QSize pixelSize(qMax(1, int(std::ceil(width() * dpr))),
                          qMax(1, int(std::ceil(height() * dpr))));

    if (!m_gridDirty && m_gridCache.size() == pixelSize && std::abs(m_gridCacheDpr - dpr) <= 0.001) {
        return;
    }

    m_gridCache = QImage(pixelSize, QImage::Format_ARGB32_Premultiplied);
    m_gridCache.fill(Qt::transparent);
    m_gridCacheDpr = dpr;

    QPainter cachePainter(&m_gridCache);
    cachePainter.scale(dpr, dpr);
    paintGridContent(&cachePainter);
    m_gridDirty = false;
}

void AudioClipTrackView::paintGridContent(QPainter* painter)
{
    if (!m_wave.isValid()) {
        return;
    }

    const double top = rulerHeight();

    //! NOTE A slim ruler strip across the top of the track carries the measure
    //! numbers, the way Guitar Pro's track view does: the numbers sit on their
    //! own quiet band instead of on top of the wave, so they stay legible even
    //! where the wave is loud.
    if (top > 0.0) {
        QColor rulerTint = m_clipColor;
        rulerTint.setAlpha(24);
        painter->fillRect(QRectF(0.0, 0.0, width(), top), rulerTint);
        painter->setPen(QPen(m_beatLineColor, 1.0));
        painter->drawLine(QPointF(0.0, top), QPointF(width(), top));

        //! NOTE Beyond the last score measure the ruler also greys a little, so
        //! the part of the audio still waiting for measures reads as unfinished.
        if (m_scoreEndTick > 0 && m_wave.endTick > m_scoreEndTick) {
            const double dimX = std::clamp(xForTick(double(m_scoreEndTick)), 0.0, double(width()));
            if (dimX < double(width())) {
                QColor dimTint(110, 116, 130);
                dimTint.setAlpha(28);
                painter->fillRect(QRectF(dimX, 0.0, double(width()) - dimX, top), dimTint);
            }
        }
    }

    //! NOTE The beat and bar grid sits over the wave, so it can still be read
    //! across the loudest parts of the clip. Beats are dashed and kept below the
    //! ruler; bars are a little heavier and run through it as separators. The
    //! part beyond the score is kept dimmer so real and not-yet-real measures
    //! are told apart at a glance.
    QColor dimBeat = m_beatLineColor;
    dimBeat.setAlphaF(m_beatLineColor.alphaF() * 0.5);
    QColor dimBar = m_barLineColor;
    dimBar.setAlphaF(m_barLineColor.alphaF() * 0.45);

    const size_t realBeats = std::min(m_beatTicks.size(), m_realBeatCount);
    paintMarks(painter, m_beatTicks, 0, realBeats, m_beatLineColor, 1.0, top + 1.0, Qt::CustomDashLine);
    paintMarks(painter, m_beatTicks, realBeats, m_beatTicks.size(), dimBeat, 1.0, top + 1.0, Qt::CustomDashLine);

    const size_t totalCells = m_barTicks.empty() ? 0 : m_barTicks.size() - 1;
    const size_t realBarLines = std::min(m_barTicks.size(), m_realMeasureCount + 1);
    paintMarks(painter, m_barTicks, 0, realBarLines, m_barLineColor, 1.7, 0.0);
    paintMarks(painter, m_barTicks, realBarLines, m_barTicks.size(), dimBar, 1.4, 0.0);
    paintBarNumbers(painter);
    paintTempoMarks(painter);

    //! NOTE Only the last grid cell - the end of the audio - carries a "+". It
    //! appears only while the audio runs past the last real measure and puts in
    //! exactly the measures needed for the score to reach the audio's end.
    if (totalCells > 0 && rulerHeight() >= 12.0) {
        QPointF center;
        if (plusButtonCenter(int(totalCells - 1), center)) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            const double radius = 6.5;
            QColor fill = m_clipColor;
            fill.setAlpha(235);
            painter->setPen(QPen(QColor(255, 255, 255, 230), 1.2));
            painter->setBrush(fill);
            painter->drawEllipse(center, radius, radius);

            painter->setPen(QPen(QColor(255, 255, 255), 1.7, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(center.x() - 3.0, center.y()), QPointF(center.x() + 3.0, center.y()));
            painter->drawLine(QPointF(center.x(), center.y() - 3.0), QPointF(center.x(), center.y() + 3.0));
            painter->restore();
        }
    }
}

bool AudioClipTrackView::plusButtonCenter(int cellIndex, QPointF& center) const
{
    if (!m_wave.isValid() || m_wave.endTick <= m_scoreEndTick || m_barTicks.size() < 2) {
        return false;
    }

    const size_t cellCount = m_barTicks.size() - 1;
    if (cellIndex < 0 || size_t(cellIndex) != cellCount - 1) {
        return false;
    }

    const double left = xForTick(double(m_barTicks[size_t(cellIndex)]));
    const double right = xForTick(double(m_barTicks[size_t(cellIndex) + 1]));
    if (!std::isfinite(left) || !std::isfinite(right)) {
        return false;
    }

    //! NOTE The button sits on the right edge of the last cell: it only comes
    //! into sight once the view has been brought to the end of the audio.
    if (right <= 0.0 || left >= double(width()) || right > double(width()) + 0.5) {
        return false;
    }

    const double ruler = rulerHeight();
    if (ruler < 12.0) {
        return false;
    }

    const double maxCx = std::max(16.0, double(width()) - 16.0);
    const double cellWidth = right - left;
    const double cx = cellWidth < 28.0
                      ? std::clamp((left + right) * 0.5, 16.0, maxCx)
                      : std::clamp(right - 10.0, 16.0, maxCx);
    if (cx < 0.0 || cx > double(width())) {
        return false;
    }

    center = QPointF(cx, ruler * 0.5);
    return true;
}

int AudioClipTrackView::plusButtonAt(const QPointF& pos) const
{
    if (!m_wave.isValid() || m_barTicks.size() < 2) {
        return -1;
    }

    const int last = int(m_barTicks.size() - 2);
    QPointF center;
    if (plusButtonCenter(last, center)
        && std::hypot(pos.x() - center.x(), pos.y() - center.y()) < 22.0) {
        return last;
    }

    return -1;
}

void AudioClipTrackView::activatePlus(int cellIndex)
{
    Q_UNUSED(cellIndex);

    //! NOTE A double tap on the "+" is still one request: without this the
    //! second tap would land on the refreshed button and add an extra empty
    //! measure right after the score had already reached the end of the audio.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastPlusActivationMs < 350) {
        return;
    }
    m_lastPlusActivationMs = now;

    appendMeasuresToAudioEnd();
}

void AudioClipTrackView::appendMeasuresToAudioEnd()
{
    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const Score* score = notation && notation->elements() ? notation->elements()->msScore() : nullptr;
    if (!score || !m_wave.isValid()) {
        return;
    }

    const Measure* lastMeasure = score->lastMeasureMM();
    int measureTicks = lastMeasure ? lastMeasure->ticks().ticks() : 0;
    if (measureTicks <= 0) {
        measureTicks = TICKS_PER_WHOLE_NOTE;
    }

    //! NOTE Only the measures still missing before the audio's end are added.
    //! When the audio already fits inside the score there is nothing for "+"
    //! to do; empty measures are added the normal way from the measure menu.
    const int remaining = m_wave.endTick - m_scoreEndTick;
    if (remaining <= 0) {
        return;
    }

    const int count = std::clamp(int((remaining + measureTicks - 1) / measureTicks), 1, 2000);
    notation->interaction()->appendMeasures(count);
}

void AudioClipTrackView::ensureWaveLayer()
{
    const double dpr = window() ? std::max(1.0, window()->devicePixelRatio()) : 1.0;
    const bool overscan = m_dragMode == DragMode::MoveClip;
    const double layerWidth = overscan ? std::max(1.0, width()) * 3.0 : std::max(1.0, width());
    const QSize pixelSize(qMax(1, int(std::ceil(layerWidth * dpr))),
                          qMax(1, int(std::ceil(std::max(1.0, height()) * dpr))));

    if (!m_waveDirty && m_waveLayer.size() == pixelSize && std::abs(m_waveLayerDpr - dpr) <= 0.001
        && m_waveLayerOverscan == overscan) {
        if (!overscan) {
            return;
        }

        const double dx = xForTick(double(m_wave.startTick) + double(m_dragDeltaTicks))
                          - xForTick(double(m_wave.startTick) + double(m_waveLayerBaseDeltaTicks));
        if (m_waveLayerLeft + dx <= 0.01 && m_waveLayerLeft + dx + m_waveLayerWidth >= width() - 0.01) {
            return;
        }

        //! NOTE Dragged further than the spare screen either side covers: hold
        //! the new position as the base and lay the spare screen out again.
        buildWaveLayer(m_dragDeltaTicks, true);
        return;
    }

    buildWaveLayer(overscan ? m_dragDeltaTicks : 0, overscan);
}

void AudioClipTrackView::buildWaveLayer(int baseDeltaTicks, bool overscan)
{
    const double dpr = window() ? std::max(1.0, window()->devicePixelRatio()) : 1.0;
    const double viewWidth = std::max(1.0, width());
    const double viewHeight = std::max(1.0, height());
    const double left = overscan ? -viewWidth : 0.0;
    const double layerWidth = overscan ? viewWidth * 3.0 : viewWidth;

    const QSize pixelSize(qMax(1, int(std::ceil(layerWidth * dpr))),
                          qMax(1, int(std::ceil(viewHeight * dpr))));
    m_waveLayer = QImage(pixelSize, QImage::Format_ARGB32_Premultiplied);
    m_waveLayer.fill(Qt::transparent);
    m_waveLayerDpr = dpr;
    m_waveLayerLeft = left;
    m_waveLayerWidth = layerWidth;
    m_waveLayerBaseDeltaTicks = baseDeltaTicks;
    m_waveLayerOverscan = overscan;
    m_waveDirty = false;

    if (!m_wave.isValid()) {
        return;
    }

    QPainter painter(&m_waveLayer);
    painter.scale(dpr, dpr);
    painter.translate(-left, 0.0);

    const double top = rulerHeight();
    const double waveHeight = std::max(1.0, viewHeight - top);
    const double centerY = top + waveHeight * 0.5;
    //! NOTE The wave is scaled by the loudest point in the whole clip, so that
    //! peak reaches the top and bottom edges of the wave area and every other
    //! point keeps its proportion. Read straight from the clip envelope, it does
    //! not move with the mixer or the clip gain: this is how loud the clip is,
    //! not how loud it is being played.
    const double maxAmplitude = std::max(waveHeight * 0.5 - 1.0, 1.0);
    const double minAmplitude = 0.75;
    const double amplitudeScale = m_waveDataMax > 1e-6 ? maxAmplitude / m_waveDataMax : 0.0;

    const double clipStart = double(m_wave.startTick) + double(baseDeltaTicks);
    const double clipEnd = double(m_wave.endTick) + double(baseDeltaTicks);
    const double from = std::max(xForTick(clipStart), left);
    const double to = std::min(xForTick(clipEnd), left + layerWidth);

    const int points = int(std::ceil(to - from));
    if (points < 1) {
        return;
    }

    QVector<QPointF> tops(points);
    QVector<QPointF> bottoms(points);

    for (int point = 0; point < points; ++point) {
        const double x = from + double(point);
        const int firstTick = int(std::floor(tickForX(x)));
        const int lastTick = int(std::ceil(tickForX(std::min(x + 1.0, to))));

        float peak = 0.f;
        float trough = 0.f;
        float rms = 0.f;
        envelopeBetween(firstTick, lastTick, baseDeltaTicks, peak, trough, rms);

        const double rawAmplitude = std::max(double(peak), double(-trough));
        const double amplitude = std::min(rawAmplitude * amplitudeScale, maxAmplitude);
        const double drawnAmplitude = std::max(amplitude, minAmplitude);

        tops[point] = QPointF(x, centerY - drawnAmplitude);
        bottoms[point] = QPointF(x, centerY + drawnAmplitude);
    }

    //! NOTE A classic DAW-style waveform: one symmetric, filled envelope around
    //! the centre line. Using the larger of the positive and negative extremes
    //! keeps the top and bottom mirrored.
    QPainterPath path;
    path.moveTo(tops.first());
    for (int point = 1; point < points; ++point) {
        path.lineTo(tops[point]);
    }
    for (int point = points - 1; point >= 0; --point) {
        path.lineTo(bottoms[point]);
    }
    path.closeSubpath();

    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    QColor wave = m_waveColor;
    wave.setAlpha(215);
    painter.setBrush(wave);
    painter.drawPath(path);
}

void AudioClipTrackView::paintStaticContent(QPainter* painter)
{
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(QRectF(0.0, 0.0, width(), height()), m_backgroundColor);

    if (!m_wave.isValid()) {
        //! NOTE With no clip loaded the panel only shows its empty-state
        //! message; drawing the score's beat grid here made it look as if a
        //! clip existed, so leave the background clean.
        return;
    }

    const double top = rulerHeight();
    const double clipStart = double(m_wave.startTick) + double(m_dragDeltaTicks);
    const double clipEnd = double(m_wave.endTick) + double(m_dragDeltaTicks);

    const double left = std::max(xForTick(clipStart), 0.0);
    const double right = std::min(xForTick(clipEnd), double(width()));

    if (right > left) {
        QColor fill = m_clipColor;
        fill.setAlpha(m_dragMode == DragMode::MoveClip ? 70 : 36);

        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRect(QRectF(left, top, right - left, height() - top));

        QColor border = m_clipColor;
        border.setAlpha(190);
        painter->setPen(QPen(border, 1.4));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(QRectF(left, top, right - left, height() - top));
    }

    ensureWaveLayer();
    if (!m_waveLayer.isNull()) {
        const double dx = xForTick(clipStart) - xForTick(double(m_wave.startTick) + double(m_waveLayerBaseDeltaTicks));
        painter->setRenderHint(QPainter::Antialiasing, false);
        painter->drawImage(QRectF(m_waveLayerLeft + dx, 0.0, m_waveLayerWidth, height()), m_waveLayer);
    }

    const double waveHeight = std::max(1.0, height() - top);
    const double centerY = top + waveHeight * 0.5;
    if (right > left) {
        QColor centerLine = m_waveColor;
        centerLine.setAlpha(90);
        painter->setPen(QPen(centerLine, 1.0));
        painter->drawLine(QPointF(left, centerY), QPointF(right, centerY));
    }

    //! NOTE Beyond the last score measure the clip and the wave under it are
    //! veiled towards the background so the part waiting to be turned into
    //! measures is visibly dimmer; the grid is painted after this, on top.
    if (m_wave.endTick > m_scoreEndTick && m_scoreEndTick >= 0) {
        const double dimFrom = std::clamp(xForTick(double(m_scoreEndTick)), 0.0, double(width()));
        const double dimTo = std::clamp(xForTick(clipEnd), 0.0, double(width()));
        if (dimTo > dimFrom) {
            QColor veil = m_backgroundColor;
            veil.setAlpha(135);
            painter->setPen(Qt::NoPen);
            painter->setBrush(veil);
            painter->drawRect(QRectF(dimFrom, 0.0, dimTo - dimFrom, height()));
        }
    }

    ensureGridCache();
    painter->setRenderHint(QPainter::Antialiasing, false);
    if (!m_gridCache.isNull()) {
        painter->drawImage(QRectF(0.0, 0.0, width(), height()), m_gridCache);
    }

    //! NOTE An end of the clip that has been slid off the score is neither drawn
    //! nor heard, so it is pointed out rather than left to be missed.
    if (clipStart < 0.0) {
        paintOffScoreMarker(painter, 1.0, true);
    }

    if (clipEnd > double(m_scoreEndTick)) {
        paintOffScoreMarker(painter, width() - 1.0, false);
    }

    paintViewOverview(painter);
}

void AudioClipTrackView::paintMarks(QPainter* painter, const std::vector<int>& ticks,
                                    size_t firstIndex, size_t lastIndex,
                                    const QColor& color, double lineWidth, double inset, Qt::PenStyle style) const
{
    if (firstIndex >= lastIndex || lastIndex > ticks.size()) {
        return;
    }

    //! NOTE A score long enough, or a zoom far enough out, for the marks to fall
    //! closer together than they can be told apart is drawn without them, rather
    //! than as a solid band.
    const double leastGap = 3.0;

    //! NOTE The marks are written down in the order they fall, so the ones off
    //! either side of the view can be skipped over rather than gone through.
    const auto begin = ticks.begin() + firstIndex;
    const auto end = ticks.begin() + lastIndex;
    const auto first = std::lower_bound(begin, end, m_viewFromTick);

    QVector<QLineF> lines;
    lines.reserve(int(std::distance(first, end)));

    double lastX = -1e9;

    for (auto it = first; it != end; ++it) {
        const double x = xForTick(double(*it));

        if (x > double(width())) {
            break;
        }

        if (x < 0.0 || x - lastX < leastGap) {
            continue;
        }

        lines.append(QLineF(x, inset, x, height()));
        lastX = x;
    }

    if (lines.isEmpty()) {
        return;
    }

    QPen pen(color, lineWidth);
    if (style == Qt::CustomDashLine) {
        pen.setCapStyle(Qt::FlatCap);
        pen.setDashPattern(QVector<qreal>{ 4.0, 3.0 });
    } else {
        pen.setStyle(style);
    }
    painter->setPen(pen);
    painter->drawLines(lines);
}

void AudioClipTrackView::paintBarNumbers(QPainter* painter) const
{
    if (m_barTicks.empty() || width() < 40.0) {
        return;
    }

    const double ruler = rulerHeight();
    if (ruler < 10.0) {
        return;
    }

    //! NOTE Too many numbers to tell apart is worse than none, so they are only
    //! written where there is room between one bar line and the next to read them.
    const double leastGap = 22.0;

    const auto first = std::lower_bound(m_barTicks.begin(), m_barTicks.end(), m_viewFromTick);
    const size_t firstIndex = size_t(std::distance(m_barTicks.begin(), first));

    QFont font = painter->font();
    font.setPixelSize(int(std::clamp(ruler * 0.58, 9.0, 12.0)));
    font.setWeight(QFont::DemiBold);
    painter->setFont(font);

    double lastX = -1e9;

    QColor dimLabel = m_labelColor;
    dimLabel.setAlphaF(m_labelColor.alphaF() * 0.45);

    const size_t numberCount = std::min(m_barTicks.size(), m_barNumbers.size());
    for (size_t index = firstIndex; index < numberCount; ++index) {
        const double x = xForTick(double(m_barTicks[index]));

        if (x > double(width())) {
            break;
        }

        if (x < 0.0 || x - lastX < leastGap) {
            continue;
        }

        lastX = x;

        painter->setPen(index < m_realMeasureCount ? m_labelColor : dimLabel);
        painter->drawText(QRectF(x + 4.0, 0.0, 80.0, ruler),
                          Qt::AlignLeft | Qt::AlignVCenter, QString::number(m_barNumbers[index]));
    }
}

void AudioClipTrackView::paintTempoMarks(QPainter* painter) const
{
    if (m_bpmChangeCells.empty() || m_barTicks.empty() || width() < 40.0) {
        return;
    }

    const double ruler = rulerHeight();
    if (ruler < 12.0) {
        return;
    }

    QFont numberFont = painter->font();
    numberFont.setPixelSize(int(std::clamp(ruler * 0.58, 9.0, 12.0)));
    numberFont.setWeight(QFont::DemiBold);
    const QFontMetricsF numberMetrics(numberFont);

    QFont tempoFont = numberFont;
    tempoFont.setPixelSize(int(std::clamp(ruler * 0.55, 9.0, 11.5)));

    const QColor tempoColor(32, 104, 172);

    const size_t cellCount = m_barTicks.size() - 1;
    for (size_t index = 0; index < m_bpmChangeCells.size(); ++index) {
        const int cell = m_bpmChangeCells[index];
        if (cell < 0 || size_t(cell) >= cellCount || size_t(cell) >= m_barNumbers.size()) {
            continue;
        }

        const double left = xForTick(double(m_barTicks[size_t(cell)]));
        const double right = xForTick(double(m_barTicks[size_t(cell) + 1]));
        if (right <= 0.0 || left >= double(width())) {
            continue;
        }

        const double numberWidth = numberMetrics.horizontalAdvance(QString::number(m_barNumbers[size_t(cell)]));
        const double labelLeft = left + 4.0 + numberWidth + std::max(8.0, ruler * 0.45);
        const double available = right - labelLeft - 4.0;
        if (available < 24.0) {
            continue;
        }

        const double bpm = m_bpmChangeValues[index];
        const double rounded = std::round(bpm);
        const QString value = std::abs(bpm - rounded) < 0.05
                              ? QString::number(int(rounded))
                              : QString::number(bpm, 'f', 1);
        const QString text = QStringLiteral("\u2669 = ") + value;

        painter->save();
        painter->setFont(tempoFont);
        const QFontMetricsF tempoMetrics(tempoFont);
        const double textWidth = tempoMetrics.horizontalAdvance(text);
        if (textWidth > available) {
            painter->restore();
            continue;
        }

        //! NOTE A quiet tinted pill keeps the tempo readable above the wave and
        //! clearly separate from the measure number next to it.
        QColor fill = tempoColor;
        fill.setAlpha(28);
        const QRectF pill(labelLeft - 3.0, ruler * 0.18, textWidth + 6.0, ruler * 0.64);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(pill, pill.height() * 0.3, pill.height() * 0.3);

        painter->setPen(tempoColor);
        painter->drawText(QRectF(labelLeft, 0.0, textWidth + 2.0, ruler),
                          Qt::AlignLeft | Qt::AlignVCenter, text);
        painter->restore();
    }
}

void AudioClipTrackView::paintOffScoreMarker(QPainter* painter, double x, bool pointingLeft) const
{
    const double top = rulerHeight();
    const double waveHeight = std::max(1.0, height() - top);
    const double size = std::min(waveHeight * 0.28, 10.0);
    const double centerY = top + waveHeight * 0.5;
    const double base = pointingLeft ? x + size : x - size;

    const QPolygonF triangle = { QPointF(x, centerY),
                                 QPointF(base, centerY - size * 0.6),
                                 QPointF(base, centerY + size * 0.6) };

    painter->setPen(Qt::NoPen);
    painter->setBrush(m_markerColor);
    painter->drawPolygon(triangle);
}

void AudioClipTrackView::syncPlaybackCursorItem()
{
    if (!m_cursorItem) {
        return;
    }

    const double x = xForTick(double(m_playbackTick));
    const bool visible = m_playbackCursorVisible && width() > 0.0 && height() > 0.0
                         && x >= 0.0 && x <= double(width());
    m_cursorItem->setVisible(visible);
    if (!visible) {
        return;
    }

    m_cursorItem->setCursorColor(m_playbackCursorColor);
    if (m_cursorItem->height() != height()) {
        m_cursorItem->setHeight(height());
    }
    m_cursorItem->setX(x - CURSOR_ITEM_WIDTH * 0.5);
}

namespace {
constexpr double OVERVIEW_VISUAL_HEIGHT = 4.0;
//! NOTE The bar must not sit flush with the bottom edge: on gesture-navigation
//! tablets the bottom strip belongs to the system home/back gesture area, and
//! touches there never reach the app. Keep a margin so the bar stays reachable.
constexpr double OVERVIEW_BOTTOM_MARGIN = 12.0;
constexpr double OVERVIEW_HIT_HEIGHT = 28.0;
constexpr double OVERVIEW_MIN_THUMB_WIDTH = 18.0;
}

bool AudioClipTrackView::overviewBarVisible() const
{
    return m_zoom > 1.01 && contentSpan() > 0.0 && width() > 0.0;
}

double AudioClipTrackView::overviewThumbWidth() const
{
    const double span = contentSpan();
    if (span <= 0.0 || width() <= 0.0) {
        return 0.0;
    }

    const double proportional = double(m_viewToTick - m_viewFromTick) / span * double(width());
    return std::clamp(proportional, std::min(OVERVIEW_MIN_THUMB_WIDTH, double(width())), double(width()));
}

double AudioClipTrackView::overviewThumbLeft() const
{
    const double span = contentSpan();
    if (span <= 0.0 || width() <= 0.0) {
        return 0.0;
    }

    const double thumbWidth = overviewThumbWidth();
    const double left = double(m_viewFromTick - m_contentFromTick) / span * double(width());
    return std::clamp(left, 0.0, std::max(0.0, double(width()) - thumbWidth));
}

void AudioClipTrackView::beginOverviewDrag(double pressX)
{
    if (!overviewBarVisible()) {
        m_dragMode = DragMode::None;
        return;
    }

    //! NOTE Taking hold of the overview bar is an explicit move away from the
    //! view the playhead is in: stop carrying the view along with playback, just
    //! as dragging the waveform itself does. "Return to playhead" turns
    //! following back on.
    m_followPlayback = false;

    const double thumbLeft = overviewThumbLeft();
    const double thumbWidth = overviewThumbWidth();
    if (pressX < thumbLeft || pressX > thumbLeft + thumbWidth) {
        //! NOTE Tapping somewhere else along the bar jumps the view to that
        //! part of the clip, and the same finger can then keep dragging it.
        const double span = contentSpan();
        const double ratio = std::clamp(pressX / width(), 0.0, 1.0);
        const int viewSpan = m_viewToTick - m_viewFromTick;
        const double centerTick = double(m_contentFromTick) + ratio * span;
        const int from = int(std::lround(centerTick - viewSpan * 0.5));
        setViewRange(from, from + viewSpan);
        update();
    }

    m_dragMode = DragMode::Overview;
    m_dragStartX = pressX;
    m_dragStartViewFromTick = m_viewFromTick;
}

void AudioClipTrackView::updateOverviewDrag(double x)
{
    if (m_dragMode != DragMode::Overview || width() <= 0.0) {
        return;
    }

    const double span = contentSpan();
    if (span <= 0.0) {
        return;
    }

    const int viewSpan = m_viewToTick - m_viewFromTick;
    const double deltaTicks = (x - m_dragStartX) / double(width()) * span;
    const int from = int(std::lround(double(m_dragStartViewFromTick) + deltaTicks));
    setViewRange(from, from + viewSpan);
    update();
}

void AudioClipTrackView::paintViewOverview(QPainter* painter) const
{
    //! NOTE Once the track is zoomed in, part of the score is off the side of it,
    //! and which part is worth knowing without having to zoom back out to see.
    if (!overviewBarVisible()) {
        return;
    }

    const double height_ = OVERVIEW_VISUAL_HEIGHT;
    const double top = height() - OVERVIEW_BOTTOM_MARGIN - height_;
    const double thumbLeft = overviewThumbLeft();
    const double thumbWidth = overviewThumbWidth();

    painter->setPen(Qt::NoPen);

    painter->setBrush(m_beatLineColor);
    painter->drawRoundedRect(QRectF(0.0, top, width(), height_), height_ * 0.5, height_ * 0.5);

    painter->setBrush(m_barLineColor);
    painter->drawRoundedRect(QRectF(thumbLeft, top, thumbWidth, height_), height_ * 0.5, height_ * 0.5);
}

void AudioClipTrackView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }

    //! NOTE Moving the clip is the one gesture here that changes the score, so
    //! it has to be meant: with a mouse it takes Alt (Option) held down, and on
    //! a touch screen it takes holding the finger still on the track for a
    //! moment. A drag with nothing held down slides the view over the score,
    //! which is how the track is moved along once it has been zoomed into; the
    //! pan only starts once the pointer has actually moved, so that a held
    //! finger is not mistaken for a drag.
    if (overviewBarVisible() && event->position().y() >= height() - OVERVIEW_BOTTOM_MARGIN - OVERVIEW_HIT_HEIGHT) {
        m_pointerPressed = true;
        m_plusPressed = false;
        m_plusCell = -1;
        m_dragMode = DragMode::None;
        beginOverviewDrag(event->position().x());
        if (m_dragMode == DragMode::Overview) {
            setKeepMouseGrab(true);
            event->accept();
            return;
        }
    }

    const int plus = plusButtonAt(event->position());
    if (plus >= 0) {
        m_pointerPressed = true;
        m_plusPressed = true;
        m_plusCell = plus;
        m_pressX = event->position().x();
        m_pressY = event->position().y();
        m_dragMode = DragMode::None;
        event->accept();
        return;
    }

    m_pointerPressed = true;
    m_pressX = event->position().x();
    m_pressY = event->position().y();
    m_dragStartX = m_pressX;
    m_dragStartViewFromTick = m_viewFromTick;
    m_dragDeltaTicks = 0;
    m_dragMode = DragMode::None;

    if (m_wave.isValid() && event->modifiers().testFlag(Qt::AltModifier)) {
        beginMoveClip(m_pressX);
    } else if (m_wave.isValid() && m_touchDown) {
        // Long-press-to-move belongs to the touch screen only; a mouse resting
        // on the track should not pick the clip up by itself.
        m_longPressTimer.start();
    }

    setKeepMouseGrab(true);

    event->accept();
}

void AudioClipTrackView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_pointerPressed) {
        QQuickPaintedItem::mouseMoveEvent(event);
        return;
    }

    if (m_plusPressed) {
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::Overview) {
        updateOverviewDrag(event->position().x());
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::None) {
        const double dx = event->position().x() - m_pressX;
        const double dy = event->position().y() - m_pressY;
        if (std::hypot(dx, dy) <= 8.0) {
            event->accept();
            return;
        }

        m_longPressTimer.stop();
        m_dragMode = DragMode::PanView;
        m_followPlayback = false;
        setCursor(Qt::ClosedHandCursor);
    }

    if (m_dragMode == DragMode::MoveClip) {
        //! NOTE The tick that was under the pointer stays under the pointer, and
        //! nothing is snapped: the clip is lined up by eye and by ear, not by a
        //! grid.
        const int delta = int(std::lround(tickForX(event->position().x()))) - m_dragAnchorTick;

        if (delta == m_dragDeltaTicks) {
            event->accept();
            return;
        }

        m_dragDeltaTicks = delta;
    } else {
        const double deltaTicks = (m_dragStartX - event->position().x()) * ticksPerPixel();
        const int span = m_viewToTick - m_viewFromTick;
        const int from = int(std::lround(double(m_dragStartViewFromTick) + deltaTicks));

        setViewRange(from, from + span);
    }

    update();

    event->accept();
}

void AudioClipTrackView::mouseReleaseEvent(QMouseEvent* event)
{
    m_longPressTimer.stop();
    if (m_plusPressed) {
        m_plusPressed = false;
        m_pointerPressed = false;
        const int cell = m_plusCell;
        m_plusCell = -1;
        if (cell >= 0 && plusButtonAt(event->position()) == cell) {
            activatePlus(cell);
        }
        event->accept();
        return;
    }

    const bool wasPressed = m_pointerPressed;
    m_pointerPressed = false;

    if (m_dragMode == DragMode::Overview) {
        m_dragMode = DragMode::None;
        m_dragDeltaTicks = 0;
        setKeepMouseGrab(false);
        setCursor(Qt::ArrowCursor);
        event->accept();
        return;
    }

    if (!wasPressed || m_dragMode == DragMode::None) {
        m_dragMode = DragMode::None;
        m_dragDeltaTicks = 0;
        setKeepMouseGrab(false);
        setCursor(Qt::ArrowCursor);

        //! NOTE A press that never turned into a drag is a tap, and a tap on
        //! the track picks out where the score is to be played from.
        if (wasPressed && event->button() == Qt::LeftButton && m_wave.isValid()) {
            seekToTick(int(std::lround(tickForX(event->position().x()))));
            event->accept();
            return;
        }

        QQuickPaintedItem::mouseReleaseEvent(event);
        return;
    }

    const bool movedClip = m_dragMode == DragMode::MoveClip;

    const int tick = m_wave.startTick + m_dragDeltaTicks;

    m_dragMode = DragMode::None;
    m_dragDeltaTicks = 0;
    if (movedClip) {
        invalidateClipVisual();
    }

    setKeepMouseGrab(false);
    setCursor(m_wave.isValid() && event->modifiers().testFlag(Qt::AltModifier) ? Qt::SizeHorCursor : Qt::ArrowCursor);

    //! NOTE The clip is only ever moved, never shortened: see the note in
    //! PlaybackCommandsController::moveAudioClip.
    if (movedClip && actionsDispatcher()) {
        actionsDispatcher()->dispatch("move-audio-clip", muse::actions::ActionData::make_arg1<int>(rawTickForPlayedTick(tick)));
    }

    update();

    event->accept();
}

void AudioClipTrackView::touchEvent(QTouchEvent* event)
{
    if (event->type() == QEvent::TouchCancel) {
        const bool hadClipDrag = m_dragMode == DragMode::MoveClip || m_dragDeltaTicks != 0;
        m_longPressTimer.stop();
        m_plusPressed = false;
        m_plusCell = -1;
        m_pointerPressed = false;
        m_touchDown = false;
        m_touchPinch = false;
        m_touchSuppressed = false;
        m_pinchPrevDistance = 0.0;
        m_dragMode = DragMode::None;
        m_dragDeltaTicks = 0;
        setCursor(Qt::ArrowCursor);
        if (hadClipDrag) {
            invalidateClipVisual();
            update();
        }
        event->accept();
        return;
    }

    if (!m_wave.isValid()) {
        QQuickPaintedItem::touchEvent(event);
        return;
    }

    const QList<QEventPoint>& points = event->points();
    QPointF active[2];
    int activeCount = 0;
    QPointF releasedPos;
    bool hasReleased = false;

    for (const QEventPoint& point : points) {
        if (point.state() == QEventPoint::Released) {
            hasReleased = true;
            releasedPos = point.position();
        } else if (activeCount < 2) {
            active[activeCount++] = point.position();
        }
    }

    const bool begin = event->type() == QEvent::TouchBegin;

    //! NOTE Two fingers zoom the track about the point between them.
    if (activeCount >= 2) {
        if (m_touchDown) {
            //! NOTE A second finger landing during a drag turns the gesture into
            //! a pinch, so the drag is dropped rather than committed half way.
            const bool hadClipDrag = m_dragMode == DragMode::MoveClip || m_dragDeltaTicks != 0;
            m_longPressTimer.stop();
            m_pointerPressed = false;
            m_touchDown = false;
            m_dragMode = DragMode::None;
            m_dragDeltaTicks = 0;
            if (hadClipDrag) {
                invalidateClipVisual();
                update();
            }
        }

        m_touchSuppressed = false;
        m_touchPinch = true;

        const QPointF a = active[0];
        const QPointF b = active[1];
        const double distance = std::hypot(b.x() - a.x(), b.y() - a.y());
        const double centerX = (a.x() + b.x()) / 2.0;

        if (!begin && m_pinchPrevDistance > 1.0 && distance > 1.0) {
            const double factor = distance / m_pinchPrevDistance;
            if (std::abs(factor - 1.0) > 0.0005) {
                pinchZoom(centerX, factor);
            }
        }

        m_pinchPrevDistance = distance;

        event->accept();
        return;
    }

    if (m_touchPinch) {
        m_pinchPrevDistance = 0.0;
        m_touchPinch = false;
        //! NOTE When one of the two fingers lifts first, the remaining finger is
        //! not allowed to start dragging or seeking - wait until it lifts too.
        m_touchSuppressed = activeCount > 0;

        event->accept();
        return;
    }

    if (m_touchSuppressed) {
        if (activeCount == 0) {
            m_touchSuppressed = false;
        }

        event->accept();
        return;
    }

    if (activeCount == 0) {
        if (!m_touchDown) {
            event->accept();
            return;
        }

        if (m_plusPressed) {
            m_plusPressed = false;
            m_touchDown = false;
            m_pointerPressed = false;
            m_longPressTimer.stop();
            const int cell = m_plusCell;
            m_plusCell = -1;
            if (cell >= 0 && hasReleased && plusButtonAt(releasedPos) == cell) {
                activatePlus(cell);
            }
            event->accept();
            return;
        }

        m_touchDown = false;
        m_pointerPressed = false;
        m_longPressTimer.stop();

        const bool movedClip = m_dragMode == DragMode::MoveClip;
        const bool wasPan = m_dragMode == DragMode::PanView || m_dragMode == DragMode::Overview;
        const int movedBy = m_dragDeltaTicks;
        const double releaseX = hasReleased ? releasedPos.x() : m_pressX;
        const int tick = m_wave.startTick + movedBy;

        m_dragMode = DragMode::None;
        m_dragDeltaTicks = 0;
        setCursor(Qt::ArrowCursor);
        if (movedClip) {
            invalidateClipVisual();
            update();
        }

        if (movedClip) {
            if (movedBy != 0 && actionsDispatcher()) {
                actionsDispatcher()->dispatch("move-audio-clip", muse::actions::ActionData::make_arg1<int>(rawTickForPlayedTick(tick)));
            }
        } else if (hasReleased && !wasPan) {
            //! NOTE A press that never turned into a drag is a tap, and a tap on
            //! the track picks out where the score is to be played from. A pan
            //! must not seek on release, or the play position would jump to
            //! wherever the finger happened to lift.
            seekToTick(int(std::lround(tickForX(releaseX))));
        }

        event->accept();
        return;
    }

    //! NOTE One finger down: hold still for a moment to pick up the clip, drag
    //! to slide the view, or tap to move the playhead.
    const QPointF pos = active[0];

    if (begin) {
        m_touchDown = true;
        m_touchPinch = false;
        m_touchSuppressed = false;
        m_pinchPrevDistance = 0.0;
        m_pointerPressed = true;
        m_pressX = pos.x();
        m_pressY = pos.y();
        m_dragStartX = pos.x();
        m_dragStartViewFromTick = m_viewFromTick;
        m_dragDeltaTicks = 0;
        m_dragMode = DragMode::None;
        m_plusPressed = false;
        m_plusCell = -1;
        if (overviewBarVisible() && pos.y() >= height() - OVERVIEW_BOTTOM_MARGIN - OVERVIEW_HIT_HEIGHT) {
            beginOverviewDrag(pos.x());
            if (m_dragMode == DragMode::Overview) {
                event->accept();
                return;
            }
        }
        const int plus = plusButtonAt(pos);
        if (plus >= 0) {
            m_plusPressed = true;
            m_plusCell = plus;
        } else {
            m_longPressTimer.start();
        }

        event->accept();
        return;
    }

    if (!m_touchDown) {
        event->accept();
        return;
    }

    if (m_plusPressed) {
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::Overview) {
        updateOverviewDrag(pos.x());
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::None) {
        const double dx = pos.x() - m_pressX;
        const double dy = pos.y() - m_pressY;
        if (std::hypot(dx, dy) <= 8.0) {
            event->accept();
            return;
        }

        m_longPressTimer.stop();
        m_dragMode = DragMode::PanView;
        m_followPlayback = false;
        setCursor(Qt::ClosedHandCursor);
    }

    if (m_dragMode == DragMode::MoveClip) {
        const int delta = int(std::lround(tickForX(pos.x()))) - m_dragAnchorTick;
        if (delta != m_dragDeltaTicks) {
            m_dragDeltaTicks = delta;
            update();
        }
    } else {
        const double deltaTicks = (m_dragStartX - pos.x()) * ticksPerPixel();
        const int span = m_viewToTick - m_viewFromTick;
        const int from = int(std::lround(double(m_dragStartViewFromTick) + deltaTicks));

        setViewRange(from, from + span);
        update();
    }

    event->accept();
    return;
}

void AudioClipTrackView::mouseDoubleClickEvent(QMouseEvent* event)
{
    //! NOTE Pressing a "+" twice is two additions (the second press is a
    //! separate click on the refreshed button), not a request to fit the view.
    if (plusButtonAt(event->position()) >= 0) {
        event->accept();
        return;
    }

    //! NOTE The whole score in one gesture, which is what is wanted after having
    //! been zoomed in to line a hit up.
    zoomToFit();

    event->accept();
}

void AudioClipTrackView::hoverMoveEvent(QHoverEvent* event)
{
    if (m_dragMode == DragMode::None) {
        //! NOTE The pointer says what can be grabbed: the "+" adds measures, the
        //! clip is grabbed with Alt held, and otherwise the view can be slid
        //! along the score once there is more of it than the track can show.
        if (plusButtonAt(event->position()) >= 0) {
            setCursor(Qt::PointingHandCursor);
        } else if (m_wave.isValid() && event->modifiers().testFlag(Qt::AltModifier)) {
            setCursor(Qt::SizeHorCursor);
        } else {
            setCursor(m_zoom > 1.01 ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
    }

    QQuickPaintedItem::hoverMoveEvent(event);
}

void AudioClipTrackView::wheelEvent(QWheelEvent* event)
{
    const QPoint pixelDelta = event->pixelDelta();
    const QPoint angleDelta = event->angleDelta();

    //! NOTE A trackpad says how far its two fingers have moved, and a mouse how
    //! far its wheel has turned, and the two are told apart by that: a trackpad
    //! slid two fingers over the track slides the view - pinching is what zooms
    //! it, and comes in as a gesture of its own - while a wheel turned over it
    //! zooms. A wheel held with Shift slides the view as well, whichever it is.
    const bool fromTrackpad = !pixelDelta.isNull();
    const bool sideways = angleDelta.y() == 0 && angleDelta.x() != 0;
    const bool heldWithShift = event->modifiers().testFlag(Qt::ShiftModifier);

    if (sideways || heldWithShift || fromTrackpad) {
        const double delta = fromTrackpad
                             ? double(pixelDelta.x() != 0 ? pixelDelta.x() : pixelDelta.y())
                             : double(angleDelta.x() != 0 ? angleDelta.x() : angleDelta.y()) / 4.0;

        m_followPlayback = false;
        scrollByPixels(-delta);
    } else {
        const double steps = double(angleDelta.y()) / 120.0;
        zoomAt(event->position().x(), std::pow(ZOOM_STEP, steps));
    }

    event->accept();
}

bool AudioClipTrackView::event(QEvent* event)
{
    //! NOTE Pinching two fingers on a trackpad is not a wheel turned, but a
    //! gesture, and is what zooms the track on one.
    if (event->type() == QEvent::NativeGesture) {
        const QNativeGestureEvent* gesture = static_cast<const QNativeGestureEvent*>(event);

        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            const QPointF local = mapFromGlobal(gesture->globalPosition());
            const double x = std::clamp(local.x(), 0.0, double(width()));

            zoomAt(x, 1.0 + gesture->value() * 2.0);
            event->accept();
            return true;
        }

        if (gesture->gestureType() == Qt::SmartZoomNativeGesture) {
            zoomToFit();
            event->accept();
            return true;
        }
    }

    return QQuickPaintedItem::event(event);
}

void AudioClipTrackView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);

    //! NOTE The wave is drawn a point at a time, and a point per pixel, so a
    //! track that has been made wider or narrower has to have it drawn again.
    if (m_viewInitialised && width() > 0.0 && m_viewToTick <= m_viewFromTick
        && m_contentToTick > m_contentFromTick) {
        //! NOTE The first rebuild may run before the item has been laid out and
        //! got its width. Set up the view now that there is room to draw it.
        if (m_wave.isValid()) {
            applyDefaultClipView();
        } else {
            applyZoom(1.0, double(m_contentFromTick + m_contentToTick) * 0.5, 0.5);
        }
    }

    syncPlaybackCursorItem();
    invalidateStatic();
}

void AudioClipTrackView::onPlayingChanged()
{
    const auto state = globalContext() ? globalContext()->playbackState() : nullptr;
    const bool playing = state && state->playbackStatus() == muse::audio::PlaybackStatus::Running;

    //! NOTE The playhead is not hidden on being stopped: unlike the score's own
    //! cursor, it says where playing is to start from, which is as much wanted
    //! while the score is stopped as while it is being played.
    m_playbackCursorVisible = true;
    m_followPlayback = true;

    if (playing) {
        m_lastPlaybackPosition = state->playbackPosition();
        m_lastPlaybackPositionUpdateTimeNs = m_elapsedTimer.nsecsElapsed();

        updatePlaybackCursorInterpolated();
        syncPlaybackCursorItem();
        m_playbackCursorTimer.start();
    } else {
        m_playbackCursorTimer.stop();
        syncPlaybackTick();
        syncPlaybackCursorItem();
    }
}

void AudioClipTrackView::syncPlaybackTick()
{
    const auto state = globalContext() ? globalContext()->playbackState() : nullptr;

    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const INotationPlaybackPtr playback = notation && notation->masterNotation()
                                          ? notation->masterNotation()->playback()
                                          : nullptr;

    if (!state || !playback) {
        return;
    }

    m_playbackTick = playback->secToPlayedTick(state->playbackPosition());
}

int AudioClipTrackView::rawTickForPlayedTick(int tick) const
{
    //! NOTE Ticks before the score begins stay negative; past the end the
    //! repeat list extrapolates the same way it does for the start of the clip.
    if (tick < 0) {
        return tick;
    }

    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const INotationPlaybackPtr playback = notation && notation->masterNotation()
                                          ? notation->masterNotation()->playback()
                                          : nullptr;

    return playback ? playback->rawTickAtPlayedTick(tick) : tick;
}

void AudioClipTrackView::seekToTick(int tick)
{
    //! NOTE Ticks on the track are played (unrolled) ticks, so the player is
    //! positioned with seekPlayedTick() directly instead of going through the
    //! written score's own tick. Clamp to the played score so a tap in the
    //! over-scroll area (clip dragged past either end) lands on the nearest real
    //! position.
    tick = qBound(0, tick, std::max(0, m_scoreEndTick));
    if (playbackController()) {
        playbackController()->seekPlayedTick(tick);

        m_playbackTick = tick;
        m_followPlayback = true;
        ensurePlaybackTickVisible(tick);
        syncPlaybackCursorItem();
    }
}

void AudioClipTrackView::updatePlaybackCursorInterpolated()
{
    const INotationPtr notation = globalContext() ? globalContext()->currentNotation() : nullptr;
    const INotationPlaybackPtr playback = notation && notation->masterNotation()
                                          ? notation->masterNotation()->playback()
                                          : nullptr;

    if (!playback) {
        return;
    }

    //! NOTE Where the score is in being played is told in seconds, and only now
    //! and then, so it is carried on by the clock in between, the way the score's
    //! own cursor is, rather than stepping from one telling to the next.
    const muse::audio::secs_t deltaSecs = (m_elapsedTimer.nsecsElapsed() - m_lastPlaybackPositionUpdateTimeNs) / 1e9;
    const int tick = playback->secToPlayedTick(m_lastPlaybackPosition + deltaSecs);

    if (tick == m_playbackTick) {
        return;
    }

    m_playbackTick = tick;

    ensurePlaybackTickVisible(tick);
    syncPlaybackCursorItem();
}

void AudioClipTrackView::ensurePlaybackTickVisible(int tick)
{
    if (!m_followPlayback) {
        return;
    }

    const double span = double(m_viewToTick - m_viewFromTick);
    if (span <= 0.0) {
        return;
    }

    //! NOTE Zoomed in, the score goes by faster than the track can show it, so
    //! the view is carried along with the playhead rather than letting it walk off
    //! the side: it is brought back a little way in from the left when it comes
    //! near either edge.
    const double margin = span * 0.08;

    if (double(tick) >= double(m_viewFromTick) + margin && double(tick) <= double(m_viewToTick) - margin) {
        return;
    }

    const double from = double(tick) - span * 0.15;

    setViewRange(int(std::lround(from)), int(std::lround(from + span)));
}

void AudioClipTrackView::returnToPlayhead()
{
    if (!m_wave.isValid()) {
        return;
    }

    const auto state = globalContext() ? globalContext()->playbackState() : nullptr;
    const bool playing = state && state->playbackStatus() == muse::audio::PlaybackStatus::Running;
    if (!playing) {
        //! NOTE While playing, m_playbackTick is already kept fresh at the
        //! cursor timer's rate. When stopped, take the exact position from the
        //! playback state so a fresh seek elsewhere is honoured immediately.
        syncPlaybackTick();
    }

    m_followPlayback = true;

    const double span = double(m_viewToTick - m_viewFromTick);
    if (span > 0.0) {
        const double from = double(m_playbackTick) - span * 0.5;
        setViewRange(int(std::lround(from)), int(std::lround(from + span)));
    }

    syncPlaybackCursorItem();
}

void AudioClipTrackView::removeClip()
{
    if (actionsDispatcher()) {
        actionsDispatcher()->dispatch("detach-audio-clip");
    }
}

void AudioClipTrackView::requestRemoveClip()
{
    if (!hasClip()) {
        return;
    }

    const std::string title = muse::trc("notation", "移除伴奏");
    const std::string text = muse::trc("notation",
                                       "确定要移除当前伴奏吗？移除后不会再播放伴奏，已调整的偏移也会一起清除。");

    if (interactive()) {
        interactive()->question(title, text, {
            muse::IInteractive::Button::Yes, muse::IInteractive::Button::No
        }, muse::IInteractive::Button::No)
        .onResolve(this, [this](const muse::IInteractive::Result& res) {
            if (res.isButton(muse::IInteractive::Button::Yes)) {
                removeClip();
            }
        });
        return;
    }

    removeClip();
}

void AudioClipTrackView::importAudio()
{
    if (actionsDispatcher()) {
        actionsDispatcher()->dispatch("attach-audio-clip");
    }
}

QColor AudioClipTrackView::backgroundColor() const
{
    return m_backgroundColor;
}

void AudioClipTrackView::setBackgroundColor(const QColor& color)
{
    if (m_backgroundColor == color) {
        return;
    }

    m_backgroundColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::clipColor() const
{
    return m_clipColor;
}

void AudioClipTrackView::setClipColor(const QColor& color)
{
    if (m_clipColor == color) {
        return;
    }

    m_clipColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::waveColor() const
{
    return m_waveColor;
}

void AudioClipTrackView::setWaveColor(const QColor& color)
{
    if (m_waveColor == color) {
        return;
    }

    m_waveColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::barLineColor() const
{
    return m_barLineColor;
}

void AudioClipTrackView::setBarLineColor(const QColor& color)
{
    if (m_barLineColor == color) {
        return;
    }

    m_barLineColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::beatLineColor() const
{
    return m_beatLineColor;
}

void AudioClipTrackView::setBeatLineColor(const QColor& color)
{
    if (m_beatLineColor == color) {
        return;
    }

    m_beatLineColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::markerColor() const
{
    return m_markerColor;
}

void AudioClipTrackView::setMarkerColor(const QColor& color)
{
    if (m_markerColor == color) {
        return;
    }

    m_markerColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::labelColor() const
{
    return m_labelColor;
}

void AudioClipTrackView::setLabelColor(const QColor& color)
{
    if (m_labelColor == color) {
        return;
    }

    m_labelColor = color;
    invalidateStaticColors();
    update();
    emit appearanceChanged();
}

QColor AudioClipTrackView::playbackCursorColor() const
{
    return m_playbackCursorColor;
}

void AudioClipTrackView::setPlaybackCursorColor(const QColor& color)
{
    if (m_playbackCursorColor == color) {
        return;
    }

    m_playbackCursorColor = color;
    syncPlaybackCursorItem();
    emit appearanceChanged();
}
