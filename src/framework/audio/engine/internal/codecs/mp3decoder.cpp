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

#include "mp3decoder.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#if (defined (_MSCVER) || defined (_MSC_VER))
#pragma warning(push)
#pragma warning(disable: 4244) // conversion from 'int' to 'short', possible loss of data
#pragma warning(disable: 4267) // conversion from 'size_t' to 'int', possible loss of data
#endif
#define DR_MP3_IMPLEMENTATION
#include "thirdparty/dr_libs/dr_mp3.h"
#if (defined (_MSCVER) || defined (_MSC_VER))
#pragma warning(pop)
#endif

using namespace muse::audio::codec;

namespace {
//! NOTE dr_mp3 does not act on the Xing/Info LAME tag. A normal encoder writes
//! its priming delay there and many files start with a silent Xing header frame,
//! so without trimming, imported MP3 waveforms sit a couple dozen milliseconds
//! to the right of the score. Parse the tag ourselves and drop the same samples
//! a gapless MP3 player does.
struct Mp3GaplessTrim {
    int startSamples = 0;
    int endSamples = 0;
};

uint32_t readBe32(const uint8_t* p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

struct Mp3FrameHeader {
    int version = 0; // 3: MPEG1, 2: MPEG2, 0: MPEG2.5
    int bitrate = 0;
    int sampleRate = 0;
    int frameLength = 0;
    int frameSamples = 0;
    bool mono = false;
};

bool parseMp3Header(const uint8_t* p, Mp3FrameHeader& out)
{
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) {
        return false;
    }

    const int version = (p[1] >> 3) & 0x3;
    const int layer = (p[1] >> 1) & 0x3;
    const int bitrateIndex = (p[2] >> 4) & 0xF;
    const int sampleRateIndex = (p[2] >> 2) & 0x3;
    const int padding = (p[2] >> 1) & 0x1;

    if (version == 1 || layer != 1 || bitrateIndex == 0 || bitrateIndex == 0xF || sampleRateIndex == 3) {
        return false;
    }

    static const int bitratesMpeg1[] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
    static const int bitratesMpeg2[] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 };
    static const int sampleRatesMpeg1[] = { 44100, 48000, 32000 };
    static const int sampleRatesMpeg2[] = { 22050, 24000, 16000 };
    static const int sampleRatesMpeg25[] = { 11025, 12000, 8000 };

    out.version = version;
    out.bitrate = version == 3 ? bitratesMpeg1[bitrateIndex] : bitratesMpeg2[bitrateIndex];
    if (version == 3) {
        out.sampleRate = sampleRatesMpeg1[sampleRateIndex];
        out.frameSamples = 1152;
    } else if (version == 2) {
        out.sampleRate = sampleRatesMpeg2[sampleRateIndex];
        out.frameSamples = 576;
    } else {
        out.sampleRate = sampleRatesMpeg25[sampleRateIndex];
        out.frameSamples = 576;
    }

    const int coefficient = version == 3 ? 144 : 72;
    out.frameLength = coefficient * out.bitrate * 1000 / out.sampleRate + padding;
    out.mono = ((p[3] >> 6) & 0x3) == 3;
    return out.frameLength > 4;
}

Mp3GaplessTrim analyzeGaplessTrim(const muse::ByteArray& data)
{
    Mp3GaplessTrim result;

    const uint8_t* raw = reinterpret_cast<const uint8_t*>(data.constData());
    const size_t size = static_cast<size_t>(data.size());
    if (!raw || size < 4) {
        return result;
    }

    size_t off = 0;
    if (size >= 10 && raw[0] == 'I' && raw[1] == 'D' && raw[2] == '3') {
        const size_t id3Size = (size_t(raw[6] & 0x7F) << 21) | (size_t(raw[7] & 0x7F) << 14)
                               | (size_t(raw[8] & 0x7F) << 7) | size_t(raw[9] & 0x7F);
        off = std::min(size, size_t(10) + id3Size);
    }

    // Find the first real Layer III frame. A little scanning skips remnants of
    // the ID3 tag or junk padding some encoders leave before the first frame.
    Mp3FrameHeader header;
    const size_t scanLimit = std::min(size, off + size_t(65536));
    bool found = false;
    for (; off + 4 <= scanLimit; ++off) {
        if (raw[off] != 0xFF) {
            continue;
        }
        Mp3FrameHeader candidate;
        if (!parseMp3Header(raw + off, candidate)) {
            continue;
        }
        if (off + size_t(candidate.frameLength) + 4 <= size) {
            Mp3FrameHeader next;
            if (!parseMp3Header(raw + off + candidate.frameLength, next)) {
                continue;
            }
        }
        header = candidate;
        found = true;
        break;
    }

    if (!found) {
        return result;
    }

    const size_t sideInfoSize = header.version == 3
                                ? (header.mono ? 17 : 32)
                                : (header.mono ? 9 : 17);
    const size_t tagOff = off + 4 + sideInfoSize;
    if (tagOff + 8 > size) {
        return result;
    }

    const bool hasXing = std::memcmp(raw + tagOff, "Xing", 4) == 0;
    const bool hasInfo = std::memcmp(raw + tagOff, "Info", 4) == 0;
    if (!hasXing && !hasInfo) {
        return result;
    }

    // dr_mp3 decodes the silent Xing/Info header frame as audio, so it must go.
    result.startSamples = header.frameSamples;

    const uint32_t flags = readBe32(raw + tagOff + 4);
    size_t pos = tagOff + 8;
    if (flags & 0x1) {
        pos += 4; // frame count
    }
    if (flags & 0x2) {
        pos += 4; // byte count
    }
    if (flags & 0x4) {
        pos += 100; // seek table
    }
    if (flags & 0x8) {
        pos += 4; // quality indicator
    }

    if (pos + 24 > size) {
        return result;
    }

    const uint8_t* lame = raw + pos;
    bool printableEncoder = true;
    for (int i = 0; i < 9; ++i) {
        if (lame[i] < 0x20 || lame[i] > 0x7E) {
            printableEncoder = false;
            break;
        }
    }
    if (!printableEncoder) {
        return result;
    }

    const int encoderDelay = (int(lame[21]) << 4) | (int(lame[22]) >> 4);
    const int padding = ((int(lame[22]) & 0x0F) << 8) | int(lame[23]);
    if (encoderDelay <= 0 && padding <= 0) {
        return result;
    }

    //! NOTE LAME's delay/padding fields describe the encoder side only. dr_mp3
    //! also keeps the 529-sample synthesis filter delay at the head of its
    //! output, so move that part of the tail trim to the front.
    constexpr int decoderDelay = 529;
    result.startSamples += encoderDelay + decoderDelay;
    result.endSamples = std::max(0, padding - decoderDelay);
    return result;
}
}

bool Mp3Decoder::decodeMemory(const ByteArray& data, AudioData& out)
{
    out = AudioData();

    drmp3 mp3;
    std::memset(&mp3, 0, sizeof(mp3));

    if (!drmp3_init_memory(&mp3, data.constData(), static_cast<size_t>(data.size()), nullptr)) {
        return false;
    }

    const size_t channels = static_cast<size_t>(mp3.channels);
    out.sampleRate = static_cast<unsigned int>(mp3.sampleRate);
    out.channels = static_cast<unsigned int>(mp3.channels);

    if (channels == 0 || out.sampleRate == 0) {
        drmp3_uninit(&mp3);
        return false;
    }

    constexpr drmp3_uint64 blockFrames = 4096;
    std::vector<float> block(static_cast<size_t>(blockFrames) * channels);

    for (;;) {
        const drmp3_uint64 readFrames = drmp3_read_pcm_frames_f32(&mp3, blockFrames, block.data());
        if (readFrames == 0) {
            break;
        }

        const size_t readSamples = static_cast<size_t>(readFrames) * channels;
        out.samples.insert(out.samples.end(), block.data(), block.data() + readSamples);
    }

    drmp3_uninit(&mp3);

    if (!out.isValid()) {
        return false;
    }

    const Mp3GaplessTrim trim = analyzeGaplessTrim(data);
    const size_t frames = out.samples.size() / channels;
    const size_t startFrames = std::min<size_t>(static_cast<size_t>(std::max(0, trim.startSamples)), frames);
    const size_t endFrames = std::min<size_t>(static_cast<size_t>(std::max(0, trim.endSamples)), frames - startFrames);

    if (startFrames > 0 || endFrames > 0) {
        auto beginIt = out.samples.begin() + static_cast<std::ptrdiff_t>(startFrames * channels);
        auto endIt = out.samples.end() - static_cast<std::ptrdiff_t>(endFrames * channels);
        out.samples.erase(endIt, out.samples.end());
        out.samples.erase(out.samples.begin(), beginIt);
    }

    return out.isValid();
}
