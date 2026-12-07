#include "CvObservations.h"

#include <QtCore/QApplicationStatic>
#include <algorithm>

#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(CvObservationLog, "Comms.CvObservation")
Q_APPLICATION_STATIC(CvObservationReceiver, _cvObservationReceiver);

std::optional<CvObservation> CvObservation::decode([[maybe_unused]] const mavlink_message_t& message)
{
#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
    if (message.msgid != MAVLINK_MSG_ID_CV_OBSERVATION || message.len > MAVLINK_MSG_ID_CV_OBSERVATION_LEN) {
        return std::nullopt;
    }

    mavlink_cv_observation_t packet{};
    mavlink_msg_cv_observation_decode(&message, &packet);
    constexpr int kBoxFields = 4;
    constexpr int kArrayLength = MAVLINK_MSG_CV_OBSERVATION_FIELD_BOXES_LEN;
    constexpr int kMaxBoxes = kArrayLength / kBoxFields;
    if (packet.source_width == 0 || packet.source_height == 0 || packet.mode > 1 || packet.box_count > kMaxBoxes ||
        packet.truncated > 1 || (packet.truncated && packet.box_count != kMaxBoxes) ||
        (packet.mode == 1 && (packet.box_count > 1 || packet.truncated))) {
        return std::nullopt;
    }

    CvObservation observation{{packet.run_id, packet.frame_id},
                              packet.result_seq,
                              {packet.source_width, packet.source_height},
                              packet.mode == 1,
                              {}};
    observation.boxes.reserve(packet.box_count);
    const int fieldsUsed = packet.box_count * kBoxFields;
    for (int i = 0; i < fieldsUsed; i += kBoxFields) {
        const int left = packet.boxes[i];
        const int top = packet.boxes[i + 1];
        const int right = packet.boxes[i + 2];
        const int bottom = packet.boxes[i + 3];
        if (left >= right || top >= bottom || right > packet.source_width || bottom > packet.source_height) {
            return std::nullopt;
        }
        observation.boxes.emplaceBack(left, top, right - left, bottom - top);
    }
    for (int i = fieldsUsed; i < kArrayLength; ++i) {
        if (packet.boxes[i] != 0) {
            return std::nullopt;
        }
    }
    return observation;
#else
    return std::nullopt;
#endif
}

bool CvObservationHistory::insert(CvObservation observation, Clock::time_point receivedAt)
{
    const auto key = observation.key;
    auto pos = std::find_if(_entries.cbegin(), _entries.cend(),
                            [key](const Entry& entry) { return entry.observation.key.runId == key.runId; });
    for (; pos != _entries.cend() && pos->observation.key.runId == key.runId; ++pos) {
        if (pos->observation.key.frameId == key.frameId) {
            // One completed result per source frame. Retransmission must not extend its lifetime.
            return false;
        }
        if (pos->observation.key.frameId > key.frameId) {
            break;
        }
    }
    if (_entries.size() == kCapacity && pos == _entries.cbegin()) {
        return false;
    }
    _entries.insert(pos, Entry{std::move(observation), receivedAt});
    if (_entries.size() > kCapacity) {
        _entries.removeFirst();
    }
    return true;
}

const CvObservationHistory::Entry* CvObservationHistory::select(VideoFrameIdentity frame, Clock::time_point now) const
{
    for (auto it = _entries.crbegin(); it != _entries.crend(); ++it) {
        const auto key = it->observation.key;
        if (key.runId == frame.runId && key.frameId <= frame.frameId) {
            // Expiry of the newest preceding observation must not revive an older box.
            return frame.frameId - key.frameId <= kMaxFrameGap && now - it->receivedAt < kMaxAge ? &*it : nullptr;
        }
    }
    return nullptr;
}

std::optional<std::pair<uint8_t, uint8_t>> cvMavlinkSource()
{
    auto* const protocol = MAVLinkProtocol::instance();
    const auto source = qEnvironmentVariable("QGC_CV_MAVLINK_SOURCE", QStringLiteral("42:191")).split(u':');
    bool systemOk = false;
    bool componentOk = false;
    const uint system = source.value(0).toUInt(&systemOk);
    const uint component = source.value(1).toUInt(&componentOk);
    if (source.size() != 2 || !systemOk || !componentOk || system < 1 || system > 255 || component < 1 ||
        component > 255 || system == static_cast<uint>(protocol->getSystemId())) {
        qCWarning(CvObservationLog) << "QGC_CV_MAVLINK_SOURCE expects <sysid>:<compid> with a distinct system ID";
        return std::nullopt;
    }
    return std::pair{static_cast<uint8_t>(system), static_cast<uint8_t>(component)};
}

#ifdef MAVLINK_MSG_ID_CV_SEARCH_ZONE
static std::optional<CvSearchZone> decodeSearchZone(const mavlink_message_t& message)
{
    if (message.len > MAVLINK_MSG_ID_CV_SEARCH_ZONE_LEN) {
        return std::nullopt;
    }
    mavlink_cv_search_zone_t packet{};
    mavlink_msg_cv_search_zone_decode(&message, &packet);
    const int left = packet.bbox[0], top = packet.bbox[1], right = packet.bbox[2], bottom = packet.bbox[3];
    if (left >= right || top >= bottom || right > packet.source_width || bottom > packet.source_height) {
        return std::nullopt;
    }
    return CvSearchZone{{packet.run_id, packet.frame_id},
                        {packet.source_width, packet.source_height},
                        {left, top, right - left, bottom - top},
                        CvObservationHistory::Clock::now()};
}
#endif

CvObservationReceiver::CvObservationReceiver()
{
#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
    const auto source = cvMavlinkSource();
    if (!source) {
        return;
    }
    connect(MAVLinkProtocol::instance(), &MAVLinkProtocol::messageReceived, this,
            [this, source = *source](LinkInterface*, const mavlink_message_t& message) {
                if (std::pair{message.sysid, message.compid} != source) {
                    return;
                }
#ifdef MAVLINK_MSG_ID_CV_SEARCH_ZONE
                if (message.msgid == MAVLINK_MSG_ID_CV_SEARCH_ZONE) {
                    const auto zone = decodeSearchZone(message);
                    if (zone && (!_searchZone || _searchZone->key.runId != zone->key.runId ||
                                 _searchZone->key.frameId < zone->key.frameId)) {
                        _searchZone = zone;
                        emit searchZoneReceived();
                    }
                    return;
                }
#endif
                if (message.msgid != MAVLINK_MSG_ID_CV_OBSERVATION) {
                    return;
                }
                auto observation = CvObservation::decode(message);
                if (!observation) {
                    qCDebug(CvObservationLog) << "Discarded invalid CV_OBSERVATION";
                    return;
                }
                const auto key = observation->key;
                const auto sequence = observation->resultSeq;
                if (_history.insert(std::move(*observation), CvObservationHistory::Clock::now())) {
                    qCDebug(CvObservationLog) << "Accepted CV_OBSERVATION" << key.runId << key.frameId << sequence;
                    emit observationReceived();
                }
            });
#endif
}

CvObservationReceiver* CvObservationReceiver::instance()
{
    return _cvObservationReceiver();
}
