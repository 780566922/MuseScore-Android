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

#include "aacdecoder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include "aacdecoder_lib.h"
#include "FDK_audio.h"

#include "mp4reader.h"

using namespace muse::audio::codec;

namespace {
//! The widest a single frame can get: HE-AAC makes two samples for every one
//! stored, and eight channels is as many as an AAC stream carries.
constexpr size_t MAX_FRAME_SAMPLES = 2048 * 8;

//! One decoder, kept alive for as long as it takes to read a file.
class AacStream
{
public:
    ~AacStream()
    {
        if (m_handle) {
            aacDecoder_Close(m_handle);
        }
    }

    bool open(const std::vector<uint8_t>& config)
    {
        if (config.empty()) {
            return false;
        }

        //! NOTE The audio is handed over as bare access units, so the decoder
        //! has to be told what it is looking at before it sees any of it. The
        //! AudioSpecificConfig taken from the file says exactly that.
        m_handle = aacDecoder_Open(TT_MP4_RAW, 1);
        if (!m_handle) {
            return false;
        }

        if (config.size() > size_t(UINT_MAX)) {
            aacDecoder_Close(m_handle);
            m_handle = nullptr;
            return false;
        }

        UCHAR* configurations[] = { const_cast<UCHAR*>(config.data()) };
        const UINT lengths[] = { UINT(config.size()) };

        if (aacDecoder_ConfigRaw(m_handle, configurations, lengths) != AAC_DEC_OK) {
            aacDecoder_Close(m_handle);
            m_handle = nullptr;
            return false;
        }
        return true;
    }

    //! Opens a bare ADTS stream (`.aac`) instead of MP4 access units. The
    //! decoder reads the stream's configuration from the ADTS headers.
    bool openAdts()
    {
        m_handle = aacDecoder_Open(TT_MP4_ADTS, 1);
        return m_handle != nullptr;
    }

    //! The run-up this decoder puts in front of the audio, in samples. The file
    //! says nothing about it, because it belongs to the decoder rather than to
    //! what was encoded.
    size_t decoderDelay() const { return m_decoderDelay; }

    //! Offers one access unit and appends whatever audio comes back out of it.
    bool decode(const uint8_t* data, size_t size, AudioData& out)
    {
        size_t left = size;

        while (left > 0) {
            UCHAR* buffers[] = { const_cast<UCHAR*>(data) };
            UINT sizes[] = { UINT(left) };
            UINT valid = UINT(left);

            if (aacDecoder_Fill(m_handle, buffers, sizes, &valid) != AAC_DEC_OK) {
                return false;
            }

            //! NOTE The decoder takes only as much as fits its own buffer. What
            //! is left over is offered again once the frames already in there
            //! have been decoded.
            const size_t copied = left - valid;
            if (copied == 0) {
                return false;
            }

            data += copied;
            left = valid;

            if (!drain(out)) {
                return false;
            }
        }

        return true;
    }

    //! Pulls the audio still held in the decoder's filter bank out of it.
    bool flush(AudioData& out)
    {
        //! NOTE The synthesis filter bank delays its output, so without this
        //! the tail of the clip would be cut off when the input runs out.
        for (int i = 0; i < 4; ++i) {
            const AAC_DECODER_ERROR error
                = aacDecoder_DecodeFrame(m_handle, m_pcm.data(), INT(m_pcm.size()), AACDEC_FLUSH);

            if (error == AAC_DEC_NOT_ENOUGH_BITS) {
                return true;
            }

            if (error != AAC_DEC_OK) {
                return false;
            }

            if (!appendFrame(out)) {
                return false;
            }
        }
        return true;
    }

private:
    //! Pulls out every frame the decoder is already able to make up, and stops
    //! asking once it wants more input than it has.
    bool drain(AudioData& out)
    {
        while (true) {
            const AAC_DECODER_ERROR error
                = aacDecoder_DecodeFrame(m_handle, m_pcm.data(), INT(m_pcm.size()), 0);

            if (error == AAC_DEC_NOT_ENOUGH_BITS) {
                return true;
            }

            if (error != AAC_DEC_OK) {
                return false;
            }

            if (!appendFrame(out)) {
                return false;
            }
        }
    }

    //! Translates the frame the decoder just produced and appends it to `out`.
    bool appendFrame(AudioData& out)
    {
        const CStreamInfo* info = aacDecoder_GetStreamInfo(m_handle);
        if (!info || info->frameSize <= 0 || info->numChannels <= 0) {
            return false;
        }

        if (info->sampleRate <= 0) {
            return false;
        }

        if (out.channels == 0) {
            out.sampleRate = unsigned(info->sampleRate);
            out.channels = unsigned(info->numChannels);
            m_decoderDelay = size_t(info->outputDelay);
        } else if (unsigned(info->numChannels) != out.channels
                   || unsigned(info->sampleRate) != out.sampleRate) {
            //! NOTE The layout has no business changing part way through.
            return false;
        }

        const size_t count = size_t(info->frameSize) * size_t(info->numChannels);
        if (count > m_pcm.size()) {
            return false;
        }

        //! NOTE The decoder hands back whole 16-bit samples, while
        //! everything else here works in the [-1, 1] range.
        for (size_t i = 0; i < count; ++i) {
            out.samples.push_back(static_cast<float>(double(m_pcm[i]) / 32768.0));
        }
        return true;
    }

    HANDLE_AACDECODER m_handle = nullptr;
    std::vector<INT_PCM> m_pcm = std::vector<INT_PCM>(MAX_FRAME_SAMPLES);
    size_t m_decoderDelay = 0;
};

//! Drops the run-up in front of the audio, and stops where the file says the
//! audio ends. There are two parts to that run-up: the one the encoder had to
//! produce before it could make any sound, which the file names, and the one
//! the decoder adds on top of it, which the file knows nothing about. Both have
//! to go, or the audio would start late by as much as a tenth of a second.
bool secondsToFrames(double seconds, double sampleRate, size_t& frames)
{
    if (!std::isfinite(seconds) || seconds < 0.0 || !std::isfinite(sampleRate) || sampleRate <= 0.0) {
        return false;
    }
    if (seconds > double(std::numeric_limits<size_t>::max()) / sampleRate) {
        return false;
    }
    const double value = std::llround(seconds * sampleRate);
    if (value < 0.0 || value > double(std::numeric_limits<size_t>::max())) {
        return false;
    }
    frames = size_t(value);
    return true;
}

bool trimToRecordedLength(const Mp4AudioTrack& track, size_t decoderDelay, AudioData& out)
{
    if (out.sampleRate == 0 || out.channels == 0 || out.samples.empty()) {
        return false;
    }

    const size_t frames = out.framesCount();
    size_t startOffset = 0;
    if (!secondsToFrames(track.startOffsetSec, double(out.sampleRate), startOffset)
        || startOffset > frames - std::min(frames, decoderDelay)) {
        return false;
    }
    const size_t start = startOffset + decoderDelay;
    if (start >= frames) {
        out.samples.clear();
        return false;
    }

    size_t length = frames - start;
    if (track.durationSec > 0.0) {
        if (!secondsToFrames(track.durationSec, double(out.sampleRate), length)) {
            return false;
        }
    }
    const size_t end = length >= frames - start ? frames : start + length;
    if (end <= start) {
        out.samples.clear();
        return false;
    }

    if (start > 0 || end < frames) {
        std::vector<float> trimmed(out.samples.begin() + start * out.channels,
                                   out.samples.begin() + end * out.channels);
        out.samples = std::move(trimmed);
    }
    return true;
}
}

namespace {
bool isAdtsStream(const muse::ByteArray& data)
{
    // ADTS syncword is twelve one-bits followed by a zero layer field.
    return data.size() >= 7 && data[0] == 0xFF && (data[1] & 0xF6) == 0xF0;
}

bool decodeAdts(const muse::ByteArray& data, muse::audio::codec::AudioData& out)
{
    AacStream stream;
    if (!stream.openAdts()) {
        return false;
    }

    if (!stream.decode(data.constData(), data.size(), out)) {
        return false;
    }

    if (!stream.flush(out)) {
        return false;
    }

    //! NOTE The accompaniment packer produces AAC-LC with FDK's encoder,
    //! which puts a fixed 2048-sample priming run-up in front of the audio.
    //! ADTS has nowhere to record it (unlike an MP4 edit list), so the
    //! decoder's own report plus that fixed run-up are dropped here; without
    //! this the packed clip starts about 85 ms late after reopening.
    constexpr size_t kAacLcEncoderPriming = 2048;
    const size_t trimFrames = kAacLcEncoderPriming + stream.decoderDelay();
    const size_t frames = out.framesCount();
    if (trimFrames > 0) {
        if (trimFrames >= frames) {
            out.samples.clear();
            return false;
        }
        out.samples.erase(out.samples.begin(), out.samples.begin() + trimFrames * out.channels);
    }

    return out.isValid();
}
}

bool AacDecoder::decodeMemory(const ByteArray& data, AudioData& out)
{
    out = AudioData();

    Mp4AudioTrack track;
    if (!Mp4Reader::read(data, track)) {
        // Bare `.aac` (ADTS) is what the accompaniment packer writes, so it
        // has to be readable here as well as `.m4a`.
        if (isAdtsStream(data)) {
            return decodeAdts(data, out);
        }
        return false;
    }

    AacStream stream;
    if (!stream.open(track.audioSpecificConfig)) {
        return false;
    }

    const uint8_t* file = data.constData();
    const size_t fileSize = data.size();

    for (const Mp4Sample& sample : track.samples) {
        if (sample.offset > fileSize || sample.size > fileSize - sample.offset) {
            return false;
        }

        if (!stream.decode(file + sample.offset, sample.size, out)) {
            return false;
        }
    }

    if (!trimToRecordedLength(track, stream.decoderDelay(), out)) {
        return false;
    }

    return out.isValid();
}
