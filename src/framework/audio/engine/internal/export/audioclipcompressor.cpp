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
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "audioclipcompressor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "aacenc_lib.h"
#include "FDK_audio.h"

#include "../codecs/audiodecoder.h"
#include "../dsp/audiomathutils.h"
#include "log.h"

using namespace muse;
using namespace muse::audio;
using namespace muse::audio::encode;
using namespace muse::audio::codec;

namespace {
constexpr int MAX_BITRATE_KBPS = 192;
constexpr int MIN_BITRATE_KBPS = 16;

int chooseBitrate(double durationSec, size_t limitBytes)
{
    if (durationSec <= 0.0) {
        return 0;
    }

    // Leave a little headroom for ADTS headers and rate rounding.
    const double budgetBits = double(limitBytes) * 8.0 * 0.94;
    const int wanted = int(std::floor(budgetBits / durationSec / 1000.0));
    return std::clamp(wanted, MIN_BITRATE_KBPS, MAX_BITRATE_KBPS);
}

bool encodeAac(const AudioData& decoded, int bitrateKbps, ByteArray& output)
{
    const unsigned int sourceChannels = decoded.channels;
    const unsigned int channels = sourceChannels == 1 ? 1 : 2;
    const unsigned int frames = static_cast<unsigned int>(decoded.framesCount());
    if (frames == 0 || bitrateKbps <= 0) {
        return false;
    }

    // Fold more than two channels down to stereo so nothing is dropped.
    std::vector<float> stereo;
    const float* input = decoded.samples.data();
    if (channels == 2 && sourceChannels != 2) {
        stereo.resize(size_t(frames) * 2);
        for (unsigned int frame = 0; frame < frames; ++frame) {
            float sum = 0.f;
            for (unsigned int ch = 0; ch < sourceChannels; ++ch) {
                sum += decoded.samples[size_t(frame) * sourceChannels + ch];
            }
            const float value = sum / float(sourceChannels);
            stereo[size_t(frame) * 2] = value;
            stereo[size_t(frame) * 2 + 1] = value;
        }
        input = stereo.data();
    }

    HANDLE_AACENCODER handle = nullptr;
    if (aacEncOpen(&handle, 0, channels) != AACENC_OK) {
        return false;
    }

    auto closeHandle = [&handle]() {
        if (handle) {
            aacEncClose(&handle);
            handle = nullptr;
        }
    };

    if (aacEncoder_SetParam(handle, AACENC_AOT, AOT_AAC_LC) != AACENC_OK) {
        closeHandle();
        return false;
    }
    if (aacEncoder_SetParam(handle, AACENC_SAMPLERATE, decoded.sampleRate) != AACENC_OK) {
        closeHandle();
        return false;
    }

    const CHANNEL_MODE mode = channels == 1 ? MODE_1 : MODE_2;
    if (aacEncoder_SetParam(handle, AACENC_CHANNELMODE, mode) != AACENC_OK
        || aacEncoder_SetParam(handle, AACENC_CHANNELORDER, 1) != AACENC_OK) {
        closeHandle();
        return false;
    }
    if (aacEncoder_SetParam(handle, AACENC_BITRATE, bitrateKbps * 1000) != AACENC_OK
        || aacEncoder_SetParam(handle, AACENC_TRANSMUX, TT_MP4_ADTS) != AACENC_OK
        || aacEncoder_SetParam(handle, AACENC_AFTERBURNER, 1) != AACENC_OK) {
        closeHandle();
        return false;
    }
    if (aacEncEncode(handle, nullptr, nullptr, nullptr, nullptr) != AACENC_OK) {
        closeHandle();
        return false;
    }

    AACENC_InfoStruct info = {};
    if (aacEncInfo(handle, &info) != AACENC_OK || info.frameLength == 0) {
        closeHandle();
        return false;
    }

    const size_t frameLength = info.frameLength;
    std::vector<INT_PCM> inputBuffer(size_t(frameLength) * channels);
    std::vector<unsigned char> outputBuffer(info.maxOutBufBytes);
    std::vector<unsigned char> encoded;

    auto runEncode = [&](int samplesToProcess) -> bool {
        AACENC_BufDesc inBufDesc = {};
        AACENC_BufDesc outBufDesc = {};
        AACENC_InArgs inArgs = {};
        AACENC_OutArgs outArgs = {};

        int inIdentifier = IN_AUDIO_DATA;
        int inSize = samplesToProcess * int(sizeof(INT_PCM));
        int inElemSize = sizeof(INT_PCM);
        void* inPtr = inputBuffer.data();

        int outIdentifier = OUT_BITSTREAM_DATA;
        int outSize = int(outputBuffer.size());
        int outElemSize = 1;
        void* outPtr = outputBuffer.data();

        inBufDesc.numBufs = 1;
        inBufDesc.bufs = &inPtr;
        inBufDesc.bufferIdentifiers = &inIdentifier;
        inBufDesc.bufSizes = &inSize;
        inBufDesc.bufElSizes = &inElemSize;

        outBufDesc.numBufs = 1;
        outBufDesc.bufs = &outPtr;
        outBufDesc.bufferIdentifiers = &outIdentifier;
        outBufDesc.bufSizes = &outSize;
        outBufDesc.bufElSizes = &outElemSize;

        inArgs.numInSamples = samplesToProcess;

        const AACENC_ERROR err = aacEncEncode(handle, &inBufDesc, &outBufDesc, &inArgs, &outArgs);
        if (err != AACENC_OK) {
            return false;
        }
        if (outArgs.numOutBytes > 0) {
            encoded.insert(encoded.end(), outputBuffer.data(), outputBuffer.data() + outArgs.numOutBytes);
        }
        return true;
    };

    const size_t totalSamples = size_t(frames) * channels;
    size_t inputOffset = 0;
    while (inputOffset < totalSamples) {
        const int samplesToProcess = int(std::min<size_t>(frameLength * channels, totalSamples - inputOffset));
        for (int i = 0; i < samplesToProcess; ++i) {
            inputBuffer[size_t(i)] = dsp::convertFloatSamples<INT_PCM>(input[inputOffset + size_t(i)], 16);
        }
        if (!runEncode(samplesToProcess)) {
            closeHandle();
            return false;
        }
        inputOffset += size_t(samplesToProcess);
        if (samplesToProcess < int(frameLength * channels)) {
            break;
        }
    }

    // Flush the frames still held inside the encoder.
    AACENC_BufDesc inBufDesc = {};
    AACENC_BufDesc outBufDesc = {};
    AACENC_InArgs inArgs = {};
    AACENC_OutArgs outArgs = {};
    int inIdentifier = IN_AUDIO_DATA;
    int inSize = 0;
    int inElemSize = sizeof(INT_PCM);
    void* inPtr = nullptr;
    int outIdentifier = OUT_BITSTREAM_DATA;
    int outSize = int(outputBuffer.size());
    int outElemSize = 1;
    void* outPtr = outputBuffer.data();
    inBufDesc.numBufs = 1;
    inBufDesc.bufs = &inPtr;
    inBufDesc.bufferIdentifiers = &inIdentifier;
    inBufDesc.bufSizes = &inSize;
    inBufDesc.bufElSizes = &inElemSize;
    outBufDesc.numBufs = 1;
    outBufDesc.bufs = &outPtr;
    outBufDesc.bufferIdentifiers = &outIdentifier;
    outBufDesc.bufSizes = &outSize;
    outBufDesc.bufElSizes = &outElemSize;
    inArgs.numInSamples = -1;

    while (true) {
        AACENC_ERROR err = aacEncEncode(handle, &inBufDesc, &outBufDesc, &inArgs, &outArgs);
        if (err == AACENC_ENCODE_EOF) {
            break;
        }
        if (err != AACENC_OK) {
            closeHandle();
            return false;
        }
        if (outArgs.numOutBytes > 0) {
            encoded.insert(encoded.end(), outputBuffer.data(), outputBuffer.data() + outArgs.numOutBytes);
        }
    }

    closeHandle();

    if (encoded.empty()) {
        return false;
    }

    output = ByteArray(encoded.data(), encoded.size());
    return true;
}
}

bool AudioClipCompressor::compressToLimit(const ByteArray& input, ByteArray& output, size_t limitBytes)
{
    output.clear();
    if (input.empty() || input.size() <= limitBytes) {
        return false;
    }

    AudioData decoded;
    if (!AudioDecoder::decodeMemory(input, decoded) || !decoded.isValid()) {
        LOGW() << "unable to decode accompaniment for packing, keeping original bytes";
        return false;
    }

    const double durationSec = double(decoded.framesCount()) / double(decoded.sampleRate);
    const int bitrateKbps = chooseBitrate(durationSec, limitBytes);
    if (bitrateKbps <= 0) {
        return false;
    }

    ByteArray aac;
    if (!encodeAac(decoded, bitrateKbps, aac)) {
        return false;
    }

    // Never trade a smaller file for a larger one (or for a broken encode).
    if (aac.size() >= input.size() || aac.size() > std::numeric_limits<int>::max()) {
        LOGW() << "packed accompaniment is not smaller (" << aac.size() << " vs " << input.size() << "), keeping original";
        return false;
    }

    LOGI() << "packed accompaniment " << input.size() << " -> " << aac.size()
           << " bytes (AAC " << bitrateKbps << " kbps, " << durationSec << " s)";
    output = std::move(aac);
    return true;
}
