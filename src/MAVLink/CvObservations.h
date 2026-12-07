#pragma once

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QRect>
#include <chrono>
#include <utility>

#include "MAVLinkMessageType.h"
#include "VideoFramePresentation.h"

std::optional<std::pair<uint8_t, uint8_t>> cvMavlinkSource();

struct CvObservation
{
    VideoFrameIdentity key;
    quint32 resultSeq = 0;
    QSize sourceSize;
    bool tracking = false;
    QList<QRect> boxes;

    static std::optional<CvObservation> decode(const mavlink_message_t& message);
};

class CvObservationHistory
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kCapacity = 10;
    static constexpr quint64 kMaxFrameGap = 30;
    static constexpr auto kMaxAge = std::chrono::seconds(1);

    struct Entry
    {
        CvObservation observation;
        Clock::time_point receivedAt;
    };

    bool insert(CvObservation observation, Clock::time_point receivedAt);
    const Entry* select(VideoFrameIdentity frame, Clock::time_point now) const;

private:
    // Runs are grouped in order of first arrival. Within a run the oldest frame is evicted first.
    QList<Entry> _entries;
};

struct CvSearchZone
{
    static constexpr auto kMaxAge = std::chrono::milliseconds(1500);
    VideoFrameIdentity key;
    QSize sourceSize;
    QRect box;
    CvObservationHistory::Clock::time_point receivedAt;
};

class CvObservationReceiver : public QObject
{
    Q_OBJECT

public:
    CvObservationReceiver();
    static CvObservationReceiver* instance();

    const CvObservationHistory& history() const { return _history; }

    const std::optional<CvSearchZone>& searchZone() const { return _searchZone; }

signals:
    void observationReceived();
    void searchZoneReceived();

private:
    CvObservationHistory _history;
    std::optional<CvSearchZone> _searchZone;
};
