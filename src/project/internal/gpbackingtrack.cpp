/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 */

#include "gpbackingtrack.h"

#include <QString>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "global/serialization/zipreader.h"
#include "io/path.h"
#include "log.h"

using namespace muse;
using namespace muse::io;
using namespace mu::engraving;

namespace mu::project {
namespace {
constexpr double GP_SAMPLE_RATE = 44100.0;

struct GpSyncPoint {
    int barIndex = 0;
    double position = 0.0;
    double frameOffset = 0.0;
    bool hasFrameOffset = false;
};

struct GpBackingInfo {
    bool enabled = false;
    QString source;
    QString assetId;
    double framePadding = 0.0;
    QString embeddedFilePath;
    QString originalFilePath;
    std::vector<GpSyncPoint> syncPoints;
};

void parseBackingTrack(QXmlStreamReader& xml, GpBackingInfo& info)
{
    while (xml.readNextStartElement()) {
        const QString name = xml.name().toString();
        if (name == QLatin1String("Enabled")) {
            info.enabled = xml.readElementText().trimmed().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
        } else if (name == QLatin1String("Source")) {
            info.source = xml.readElementText().trimmed();
        } else if (name == QLatin1String("AssetId")) {
            info.assetId = xml.readElementText().trimmed();
        } else if (name == QLatin1String("FramePadding")) {
            info.framePadding = xml.readElementText().trimmed().toDouble();
        } else {
            xml.skipCurrentElement();
        }
    }
}

void parseAsset(QXmlStreamReader& xml, GpBackingInfo& info, const QString& id)
{
    if (info.assetId.isEmpty() || id != info.assetId) {
        // Not the backing track asset: skip its children without decoding them.
        xml.skipCurrentElement();
        return;
    }

    while (xml.readNextStartElement()) {
        const QString name = xml.name().toString();
        if (name == QLatin1String("OriginalFilePath")) {
            info.originalFilePath = xml.readElementText().trimmed();
        } else if (name == QLatin1String("EmbeddedFilePath")) {
            info.embeddedFilePath = xml.readElementText().trimmed();
        } else {
            xml.skipCurrentElement();
        }
    }
}

void parseAssets(QXmlStreamReader& xml, GpBackingInfo& info)
{
    while (xml.readNextStartElement()) {
        const QString name = xml.name().toString();
        if (name == QLatin1String("Asset")) {
            const QString id = xml.attributes().value(QLatin1String("id")).toString();
            parseAsset(xml, info, id);
        } else {
            xml.skipCurrentElement();
        }
    }
}

void parseAutomation(QXmlStreamReader& xml, std::vector<GpSyncPoint>& syncPoints)
{
    QString type;
    GpSyncPoint point;
    int barFromValue = -1;

    while (xml.readNextStartElement()) {
        const QString name = xml.name().toString();
        if (name == QLatin1String("Type")) {
            type = xml.readElementText().trimmed();
        } else if (name == QLatin1String("Bar")) {
            point.barIndex = xml.readElementText().trimmed().toInt();
        } else if (name == QLatin1String("Position")) {
            point.position = xml.readElementText().trimmed().toDouble();
        } else if (name == QLatin1String("Value")) {
            while (xml.readNextStartElement()) {
                const QString valueName = xml.name().toString();
                if (valueName == QLatin1String("BarIndex")) {
                    barFromValue = xml.readElementText().trimmed().toInt();
                } else if (valueName == QLatin1String("FrameOffset")) {
                    point.frameOffset = xml.readElementText().trimmed().toDouble();
                    point.hasFrameOffset = true;
                } else {
                    xml.skipCurrentElement();
                }
            }
        } else {
            xml.skipCurrentElement();
        }
    }

    if (type == QLatin1String("SyncPoint") && point.hasFrameOffset) {
        if (barFromValue >= 0) {
            point.barIndex = barFromValue;
        }
        syncPoints.push_back(point);
    }
}

void parseMasterTrack(QXmlStreamReader& xml, GpBackingInfo& info)
{
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("Automations")) {
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("Automation")) {
                    parseAutomation(xml, info.syncPoints);
                } else {
                    xml.skipCurrentElement();
                }
            }
        } else {
            xml.skipCurrentElement();
        }
    }
}

GpBackingInfo parseGpif(const QByteArray& gpif)
{
    GpBackingInfo info;
    QXmlStreamReader xml(gpif);

    while (!xml.atEnd()) {
        const QXmlStreamReader::TokenType token = xml.readNext();
        if (token != QXmlStreamReader::StartElement) {
            continue;
        }
        const QString name = xml.name().toString();
        if (name == QLatin1String("BackingTrack")) {
            parseBackingTrack(xml, info);
        } else if (name == QLatin1String("MasterTrack")) {
            parseMasterTrack(xml, info);
        } else if (name == QLatin1String("Assets")) {
            parseAssets(xml, info);
        }
    }

    if (xml.hasError()) {
        LOGW() << "Guitar Pro GPIF parse error: " << xml.errorString().toStdString();
    }
    return info;
}

int tickAtSyncPoint(const MasterScore* score, const GpSyncPoint& point)
{
    if (!score) {
        return 0;
    }
    const Measure* measure = score->crMeasure(point.barIndex);
    if (!measure) {
        // Sync point past the end of the imported score: only the score start
        // can be used as an anchor.
        return 0;
    }
    const int measureTicks = measure->ticks().ticks();
    const double ratio = std::clamp(point.position, 0.0, 1.0);
    return measure->tick().ticks() + int(std::llround(ratio * double(measureTicks)));
}
}

bool GpBackingTrackReader::isGuitarProSuffix(const std::string& suffix)
{
    std::string s = suffix;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s == "gp" || s == "gp3" || s == "gp4" || s == "gp5" || s == "gpx" || s == "gtp";
}

GpBackingTrackReader::Result GpBackingTrackReader::read(const muse::io::path_t& gpPath, const MasterScore* score)
{
    Result result;

    ZipReader zip(gpPath);
    if (!zip.exists() || zip.hasError()) {
        return result;
    }
    if (!zip.fileExists("Content/score.gpif")) {
        return result;
    }

    const ByteArray gpifData = zip.fileData("Content/score.gpif");
    if (gpifData.empty()) {
        return result;
    }

    const GpBackingInfo info = parseGpif(gpifData.toQByteArray());
    if (!info.enabled || info.source != QLatin1String("Local") || info.embeddedFilePath.isEmpty()) {
        return result;
    }
    if (!zip.fileExists(info.embeddedFilePath.toStdString())) {
        LOGW() << "Guitar Pro backing track asset is missing from the archive: "
               << info.embeddedFilePath.toStdString();
        return result;
    }

    const ByteArray audioData = zip.fileData(info.embeddedFilePath.toStdString());
    if (audioData.empty()) {
        return result;
    }

    // Pick the earliest sync point: usually bar 0 position 0. It tells where
    // in the audio file the score start is, which is exactly the clip offset.
    int tick = 0;
    double audioTime = 0.0;
    bool hasAnchor = false;

    if (!info.syncPoints.empty()) {
        const GpSyncPoint* first = &info.syncPoints.front();
        for (const GpSyncPoint& p : info.syncPoints) {
            if (p.barIndex < first->barIndex
                || (p.barIndex == first->barIndex && p.position < first->position)) {
                first = &p;
            }
        }
        tick = tickAtSyncPoint(score, *first);
        audioTime = (first->frameOffset - info.framePadding) / GP_SAMPLE_RATE;
        hasAnchor = true;
    }

    AudioClipInfo clip;
    std::string ext = io::suffix(info.embeddedFilePath.toStdString());
    if (!ext.empty() && ext.front() != '.') {
        ext.insert(ext.begin(), '.');
    }
    clip.fileName = String::fromUtf8("gp-backing-track" + (ext.empty() ? std::string(".bin") : ext));

    if (hasAnchor && audioTime < 0.0) {
        // The audio begins later than the sync point: keep the audio untrimmed
        // and start the clip later in the score (score ticks at that offset).
        const double bps = score ? score->tempo(Fraction(0, 1)).val : 2.0; // quarter notes per second
        const int ticksPerSecond = int(std::llround(bps * double(Constants::DIVISION)));
        clip.startTick = tick + int(std::llround((-audioTime) * double(ticksPerSecond)));
        clip.inOffset = 0.0;
    } else {
        clip.startTick = tick;
        clip.inOffset = hasAnchor ? audioTime : 0.0;
    }
    clip.outOffset = -1.0;

    result.valid = true;
    result.clip = clip;
    result.data = audioData;
    return result;
}
}
