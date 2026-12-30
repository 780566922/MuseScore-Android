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

#include "audiofilesource.h"

#include <algorithm>
#include <cmath>

using namespace muse;
using namespace muse::audio;
using namespace muse::audio::synth;

AudioFileSource::AudioFileSource(const audio::AudioInputParams& params, const modularity::ContextPtr& iocCtx)
    : AbstractSynthesizer(params, iocCtx)
{
}

void AudioFileSource::setAudioData(const std::shared_ptr<codec::AudioData>& data)
{
    m_data = data;
}

void AudioFileSource::setTimelineStart(secs_t startSec)
{
    m_timelineStart = startSec;
}

void AudioFileSource::setTrim(secs_t inSec, secs_t outSec)
{
    m_inSec = inSec;
    m_outSec = outSec;
}

std::string AudioFileSource::name() const
{
    return "Audio File";
}

AudioSourceType AudioFileSource::type() const
{
    return AudioSourceType::AudioFile;
}

bool AudioFileSource::isValid() const
{
    return m_data != nullptr && m_data->isValid();
}

void AudioFileSource::setOutputSpec(const OutputSpec& spec)
{
    m_outputSpec = spec;
}

const mpe::PlaybackData& AudioFileSource::playbackData() const
{
    return m_playbackData;
}

bool AudioFileSource::isActive() const
{
    return m_active.load(std::memory_order_acquire);
}

void AudioFileSource::setIsActive(bool active)
{
    m_active.store(active, std::memory_order_release);
}

msecs_t AudioFileSource::playbackPosition() const
{
    //! NOTE: msecs_t is expressed in microseconds throughout the engine.
    return static_cast<msecs_t>(m_positionSec.load(std::memory_order_acquire) * 1000000.0);
}

void AudioFileSource::setPlaybackPosition(const msecs_t newPosition)
{
    m_positionSec.store(static_cast<secs_t>(newPosition) / 1000000.0, std::memory_order_release);
}

unsigned int AudioFileSource::audioChannelsCount() const
{
    return m_outputSpec.isValid() ? m_outputSpec.audioChannelCount : 2;
}

async::Channel<unsigned int> AudioFileSource::audioChannelsCountChanged() const
{
    return m_channelsCountChanged;
}

void AudioFileSource::flushSound()
{
    // nothing to flush: the source has no internal state beyond its position
}

void AudioFileSource::setupSound(const mpe::PlaybackSetupData&)
{
}

void AudioFileSource::setupEvents(const mpe::PlaybackData& playbackData)
{
    m_playbackData = playbackData;
}

samples_t AudioFileSource::process(float* buffer, samples_t samplesPerChannel)
{
    IF_ASSERT_FAILED(samplesPerChannel > 0) {
        return 0;
    }

    if (!isValid() || !m_outputSpec.isValid()) {
        return 0;
    }

    const double rate = static_cast<double>(m_data->sampleRate);
    const double frames = static_cast<double>(m_data->framesCount());
    const audioch_t outChannels = m_outputSpec.audioChannelCount;

    //! NOTE The engine goes idle when the score is stopped or paused, and it
    //! asks every source for samples either way. A clip has no voices for the
    //! engine to stop - what keeps it sounding is its position on the timeline -
    //! so the silence has to be produced here. Without this the clip plays on
    //! over a score that has stood still.
    if (!m_active.load(std::memory_order_acquire)) {
        std::fill(buffer, buffer + samplesPerChannel * outChannels, 0.f);
        return samplesPerChannel;
    }

    const double positionSec = m_positionSec.load(std::memory_order_acquire);

    const double startFrame = m_inSec * rate;
    double endFrame = frames;
    if (m_outSec >= 0.0) {
        endFrame = std::min(frames, static_cast<double>(m_outSec) * rate);
    }

    const secs_t clipTime = positionSec - m_timelineStart + m_inSec;

    for (samples_t i = 0; i < samplesPerChannel; ++i) {
        const double frame = (clipTime + static_cast<double>(i) / static_cast<double>(m_outputSpec.sampleRate)) * rate;

        float* out = buffer + i * outChannels;

        if (frame < startFrame || frame >= endFrame || frame < 0.0) {
            std::fill(out, out + outChannels, 0.f);
            continue;
        }

        readFrame(frame, out, outChannels);
    }

    m_positionSec.store(positionSec + static_cast<double>(samplesPerChannel) / static_cast<double>(m_outputSpec.sampleRate),
                        std::memory_order_release);

    return samplesPerChannel;
}

void AudioFileSource::readFrame(double frame, float* out, audioch_t outChannels) const
{
    const size_t frames = m_data->framesCount();
    const audioch_t srcChannels = static_cast<audioch_t>(m_data->channels);

    const double floorFrame = std::floor(frame);
    const size_t f0 = static_cast<size_t>(floorFrame);
    const float frac = static_cast<float>(frame - floorFrame);

    const size_t f1 = std::min(f0 + 1, frames - 1);

    if (outChannels == 1 && srcChannels > 1) {
        //! NOTE Down-mix to mono by averaging all source channels; taking only
        //! the first channel would silently drop half of a stereo clip.
        auto averageAt = [&](size_t frameIndex) {
            float sum = 0.f;
            for (audioch_t ch = 0; ch < srcChannels; ++ch) {
                sum += m_data->samples[frameIndex * srcChannels + ch];
            }
            return sum / static_cast<float>(srcChannels);
        };
        const float s0 = averageAt(f0);
        const float s1 = averageAt(f1);
        out[0] = s0 + (s1 - s0) * frac;
        return;
    }

    for (audioch_t ch = 0; ch < outChannels; ++ch) {
        const audioch_t srcChannel = std::min(ch, static_cast<audioch_t>(srcChannels - 1));

        const float s0 = m_data->samples[f0 * srcChannels + srcChannel];
        const float s1 = m_data->samples[f1 * srcChannels + srcChannel];

        out[ch] = s0 + (s1 - s0) * frac;
    }
}
