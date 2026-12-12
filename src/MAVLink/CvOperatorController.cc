#include "CvOperatorController.h"

#include <QtCore/QRandomGenerator>
#include <algorithm>
#include <array>
#include <limits>
#include <utility>

#include "CvObservations.h"
#include "LinkInterface.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(CvOperatorLog, "Comms.CvOperator")

namespace {
constexpr auto kStateTimeoutMs = 1500;

#ifdef MAVLINK_MSG_ID_CV_STATE
constexpr int kGroupRetryMs = 1000;

static_assert(static_cast<int>(CV_APP_STATE_SEARCH) == CvOperatorController::Search);
static_assert(static_cast<int>(CV_APP_STATE_TRACK) == CvOperatorController::Track);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL) == CvOperatorController::Manual);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL_DRAW) == CvOperatorController::Draw);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL_REFINE) == CvOperatorController::Refine);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL_CATCHUP) == CvOperatorController::Catchup);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL_FAILED) == CvOperatorController::ManualFailed);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL_TRACK) == CvOperatorController::ManualTrack);

struct DetectionGroup
{
    QLatin1StringView id;
    uint16_t bit;
};

constexpr DetectionGroup kDetectionGroups[] = {
    {QLatin1StringView("PERSON"), CV_DETECTION_GROUP_PERSON},
    {QLatin1StringView("CAR"), CV_DETECTION_GROUP_CAR},
    {QLatin1StringView("TRUCK"), CV_DETECTION_GROUP_TRUCK},
    {QLatin1StringView("BUILDING"), CV_DETECTION_GROUP_BUILDING},
    {QLatin1StringView("AIRPLANE"), CV_DETECTION_GROUP_AIRPLANE},
    {QLatin1StringView("TRAIN"), CV_DETECTION_GROUP_TRAIN},
    {QLatin1StringView("MOTORCYCLE"), CV_DETECTION_GROUP_MOTORCYCLE},
    {QLatin1StringView("HELICOPTER"), CV_DETECTION_GROUP_HELICOPTER},
    {QLatin1StringView("TANK"), CV_DETECTION_GROUP_TANK},
    {QLatin1StringView("BOAT"), CV_DETECTION_GROUP_BOAT},
    {QLatin1StringView("SHIP"), CV_DETECTION_GROUP_SHIP},
};

QString reasonText(uint8_t reason)
{
    switch (reason) {
        case CV_OPERATOR_REASON_LOCAL_PREVIEW:
            return CvOperatorController::tr("Local preview has control");
        case CV_OPERATOR_REASON_WRONG_RUN:
            return CvOperatorController::tr("CV application has restarted");
        case CV_OPERATOR_REASON_UNSUPPORTED_ACTION:
            return CvOperatorController::tr("Action is unavailable");
        case CV_OPERATOR_REASON_INVALID_REQUEST:
            return CvOperatorController::tr("Invalid request");
        case CV_OPERATOR_REASON_BUSY:
            return CvOperatorController::tr("Another request is still in progress");
        case CV_OPERATOR_REASON_INVALID_STATE:
            return CvOperatorController::tr("CV mode or tracking operation changed");
        case CV_OPERATOR_REASON_OBSERVATION_EXPIRED:
            return CvOperatorController::tr("Observation expired");
        case CV_OPERATOR_REASON_FRAME_EXPIRED:
            return CvOperatorController::tr("Source frame expired");
        case CV_OPERATOR_REASON_BOX_MISMATCH:
            return CvOperatorController::tr("The selected box no longer matches the observation");
        case CV_OPERATOR_REASON_AMBIGUOUS_BOX:
            return CvOperatorController::tr("The selected box is ambiguous");
        case CV_OPERATOR_REASON_TRACKER_ERROR:
            return CvOperatorController::tr("Tracker initialization failed");
        case CV_OPERATOR_REASON_REQUEST_EXPIRED:
            return CvOperatorController::tr("Request expired before it could be processed");
        case CV_OPERATOR_REASON_INVALID_BOX:
            return CvOperatorController::tr("The region is invalid for this frame");
        case CV_OPERATOR_REASON_DRAW_EXPIRED:
            return CvOperatorController::tr("Editing time expired");
        case CV_OPERATOR_REASON_CANCELLED:
            return CvOperatorController::tr("Manual attempt cancelled");
        case CV_OPERATOR_REASON_REPLAY_ERROR:
            return CvOperatorController::tr("Manual tracking failed");
        case CV_OPERATOR_REASON_TEMPLATE_ERROR:
            return CvOperatorController::tr("Could not save the drawn region");
        default:
            return CvOperatorController::tr("Unknown reason");
    }
}
#endif
}  // namespace

CvOperatorController::CvOperatorController(QObject* parent)
    : QObject(parent)
    , _requested(qEnvironmentVariableIntValue("QGC_CV_OPERATOR") == 1 &&
                 qEnvironmentVariableIntValue("QGC_CV_OPERATOR_DEMO") != 1)
{
    _stateTimer.setSingleShot(true);
    _stateTimer.setTimerType(Qt::PreciseTimer);
    _stateTimer.setInterval(kStateTimeoutMs);
    connect(&_stateTimer, &QTimer::timeout, this, &CvOperatorController::_offline);

    _requestTimer.setSingleShot(true);
    _requestTimer.setTimerType(Qt::PreciseTimer);
    _requestTimer.setInterval(kRequestTimeoutMs);
    connect(&_requestTimer, &QTimer::timeout, this, [this] {
        _finish(_pending && _pending->completed ? tr("Request completed · classes not confirmed")
                                                : tr("No reply · outcome unknown"));
    });

#ifdef MAVLINK_MSG_ID_CV_STATE
    if (qEnvironmentVariableIntValue("QGC_CV_OPERATOR_DEMO") == 1) {
        return;
    }
    _source = cvMavlinkSource();
    if (_source) {
        connect(MAVLinkProtocol::instance(), &MAVLinkProtocol::messageReceived, this, &CvOperatorController::_receive);
    }
#endif
}

bool CvOperatorController::allowsObservation(quint64 runId, bool tracking) const
{
    return online() && runId == _runId && (tracking ? _mode == Track || _mode == ManualTrack : _mode == Search);
}

int CvOperatorController::drawRemainingMs() const
{
    return static_cast<int>(std::min<qint64>(
        std::numeric_limits<int>::max(),
        std::max<qint64>(0, std::chrono::ceil<std::chrono::milliseconds>(_drawDeadline - Clock::now()).count())));
}

bool CvOperatorController::interruptible() const
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    return _pending && _pending->action == CV_OPERATOR_ACTION_CONFIRM_LIVE && _pending->accepted;
#else
    return false;
#endif
}

bool CvOperatorController::prepareSelection(VideoFrameIdentity identity, qsizetype index, const QRect& box,
                                            Clock::time_point expires)
{
    _prepared.reset();
    _ambiguousSelection = false;
    if (!remoteControlAllowed() || waiting() || !allowsObservation(identity.runId, false) ||
        index < 0 || index >= 24 || box.isEmpty() || Clock::now() >= expires) {
        return false;
    }
    _prepared = Selection{identity, index, box, expires};
    return true;
}

void CvOperatorController::prepareAmbiguousSelection()
{
    _prepared.reset();
    _ambiguousSelection = true;
}

void CvOperatorController::sendSelection()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    const bool ambiguous = std::exchange(_ambiguousSelection, false);
    const auto selection = std::exchange(_prepared, std::nullopt);
    if (waiting()) {
        return;
    }
    if (ambiguous && remoteControlAllowed() && _mode == Search) {
        _finish(tr("Selection ambiguous · more than one box covers this point"));
        return;
    }
    if (!selection) {
        return;
    }
    if (!remoteControlAllowed() || !allowsObservation(selection->identity.runId, false) ||
        Clock::now() >= selection->expires) {
        _finish(tr("Selection expired or CV mode changed"));
        return;
    }
    _send(CV_OPERATOR_ACTION_SELECT_SEARCH, 0, selection->identity.frameId, selection->box,
          static_cast<uint8_t>(selection->index));
#endif
}

void CvOperatorController::stopTrack()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && !waiting() && _mode == Track && _operationId != 0) {
        _send(CV_OPERATOR_ACTION_STOP_TRACK, _operationId);
    }
#endif
}

void CvOperatorController::enterManual()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && !waiting() && _mode == Search && !_sourceSize.isEmpty()) {
        _send(CV_OPERATOR_ACTION_ENTER_MANUAL);
    }
#endif
}

void CvOperatorController::exitManual()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && manualSession() && (!waiting() || interruptible())) {
        _send(CV_OPERATOR_ACTION_EXIT_MANUAL, _operationId);
    }
#endif
}

void CvOperatorController::retryManual()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && manualSession() && (!waiting() || interruptible()) &&
        (_mode == Catchup || _mode == ManualTrack || _mode == ManualFailed)) {
        _send(CV_OPERATOR_ACTION_CANCEL_MANUAL, _operationId);
    }
#endif
}

bool CvOperatorController::beginDraw(VideoFrameIdentity identity)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && manualSession() && !waiting() && _mode == Manual && identity.runId == _runId) {
        return _send(CV_OPERATOR_ACTION_BEGIN_MANUAL, _operationId, identity.frameId);
    }
#else
    Q_UNUSED(identity)
#endif
    return false;
}

bool CvOperatorController::saveTemplate(const QRect& box)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && manualSession() && !waiting() && _mode == Draw) {
        return _send(CV_OPERATOR_ACTION_SAVE_TEMPLATE, _operationId, 0, box);
    }
#else
    Q_UNUSED(box)
#endif
    return false;
}

bool CvOperatorController::confirmLive(VideoFrameIdentity identity, const QRect& box)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && manualSession() && !waiting() && _mode == Refine && identity.runId == _runId) {
        return _send(CV_OPERATOR_ACTION_CONFIRM_LIVE, _operationId, identity.frameId, box);
    }
#else
    Q_UNUSED(identity)
    Q_UNUSED(box)
#endif
    return false;
}

QStringList CvOperatorController::detectionGroups() const
{
    QStringList groups;
#ifdef MAVLINK_MSG_ID_CV_STATE
    uint16_t remaining = _detectionGroups;
    for (const auto& [id, bit] : kDetectionGroups) {
        if (remaining & bit) {
            groups.append(id.toString());
            remaining &= ~bit;
        }
    }
    // Never present a partial selection from an incompatible peer.
    if (remaining) {
        return {};
    }
#endif
    return groups;
}

bool CvOperatorController::setDetectionGroups(const QStringList& groups)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (!remoteControlAllowed() || waiting() || detectionGroups().isEmpty() || groups.isEmpty()) {
        return false;
    }
    uint16_t mask = 0;
    for (const auto& group : groups) {
        const auto* entry = std::ranges::find(kDetectionGroups, group, &DetectionGroup::id);
        if (entry == std::end(kDetectionGroups)) {
            return false;
        }
        mask |= entry->bit;
    }
    return mask != _detectionGroups && _send(CV_OPERATOR_ACTION_SET_DETECTION_GROUPS, 0, 0, {}, 0, mask);
#else
    Q_UNUSED(groups)
    return false;
#endif
}

bool CvOperatorController::_send(uint8_t action, quint64 operationId, quint64 frameId, const QRect& box, uint8_t index,
                                 uint16_t groupMask)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (!_source || !_link || !_link->isConnected() || !_link->mavlinkChannelIsSet()) {
        _offline();
        return false;
    }
    quint64 requestId = QRandomGenerator::global()->generate64();
    if (requestId == 0) {
        requestId = 1;
    }

    std::array<uint16_t, 4> bbox{};
    if (!box.isEmpty()) {
        bbox = {static_cast<uint16_t>(box.x()), static_cast<uint16_t>(box.y()),
                static_cast<uint16_t>(box.x() + box.width()), static_cast<uint16_t>(box.y() + box.height())};
    }
    const auto sender = static_cast<uint8_t>(MAVLinkProtocol::instance()->getSystemId());
    mavlink_message_t message{};
    mavlink_msg_cv_operator_request_pack_chan(sender, MAVLinkProtocol::getComponentId(), _link->mavlinkChannel(),
                                              &message, _runId, requestId, action, _source->first, _source->second,
                                              frameId, operationId, bbox.data(), index, groupMask);
    _pending = Pending{_runId, requestId, action, groupMask};
    _setFeedback(tr("Waiting for CV reply"));
    _requestTimer.start();
    qCDebug(CvOperatorLog) << "Sent CV operator request" << requestId << action << _runId << frameId;
    _link->sendMessageThreadSafe(message);
    if (groupMask) {
        // One retry in the original timeout window. Keep the same request ID and payload.
        QTimer::singleShot(kGroupRetryMs, this, [this, requestId, message]() mutable {
            if (_pending && _pending->requestId == requestId && !_pending->completed && !_pending->accepted &&
                remoteControlAllowed() && !detectionGroups().isEmpty() && _link && _link->isConnected() &&
                _link->mavlinkChannelIsSet()) {
                _link->sendMessageThreadSafe(message);
            }
        });
    }
    emit requestChanged();
    return true;
#else
    Q_UNUSED(action)
    Q_UNUSED(operationId)
    Q_UNUSED(frameId)
    Q_UNUSED(box)
    Q_UNUSED(index)
    Q_UNUSED(groupMask)
    return false;
#endif
}

void CvOperatorController::_receive(LinkInterface* link, const mavlink_message_t& message)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (!_source || std::pair{message.sysid, message.compid} != *_source ||
        !link || !link->isConnected() || link->isLogReplay() || (online() && _link != link)) {
        return;
    }
    if (message.msgid == MAVLINK_MSG_ID_CV_STATE && message.len <= MAVLINK_MSG_ID_CV_STATE_LEN) {
        mavlink_cv_state_t state{};
        mavlink_msg_cv_state_decode(&message, &state);
        if (state.state > CV_APP_STATE_MANUAL_TRACK || state.remote_control_allowed > 1 ||
            (state.operation_id && (state.state == CV_APP_STATE_SEARCH || !state.remote_control_allowed)) ||
            (state.state > CV_APP_STATE_MANUAL && !state.operation_id) ||
            bool(state.source_width) != bool(state.source_height) ||
            (state.remaining_ms && state.state != CV_APP_STATE_MANUAL_DRAW) || _previousRunId == state.run_id) {
            return;
        }
        const bool wasWaiting = waiting();
        if (_hasState && state.run_id == _runId) {
            const quint32 delta = state.state_seq - _stateSeq;
            if (delta == 0 || delta >= (quint32{1} << 31)) {
                return;
            }
        } else if (_hasState) {
            _previousRunId = _runId;
            _prepared.reset();
            _ambiguousSelection = false;
            if (wasWaiting) {
                _finish(tr("CV restarted · outcome unknown"));
            } else if (!_feedback.isEmpty()) {
                _finish({});
            }
        }

        if (_link != link) {
            disconnect(_disconnected);
            disconnect(_destroyed);
            _link = link;
            _disconnected = connect(link, &LinkInterface::disconnected, this, &CvOperatorController::_offline);
            _destroyed = connect(link, &QObject::destroyed, this, &CvOperatorController::_offline);
        }
        const QSize size(state.source_width, state.source_height);
        const bool groupsChanged = _runId != state.run_id || _detectionGroups != state.detection_groups;
        const bool phaseChanged =
            _runId != state.run_id || int(_mode) != state.state || _operationId != state.operation_id;
        const bool reasonChanged = _stateReason != state.reason;
        const bool changed = !online() || phaseChanged || reasonChanged ||
                             _remoteAllowed != bool(state.remote_control_allowed) || _sourceSize != size;
        _hasState = true;
        _runId = state.run_id;
        _stateSeq = state.state_seq;
        _detectionGroups = state.detection_groups;
        _mode = static_cast<Mode>(state.state);
        _remoteAllowed = state.remote_control_allowed;
        _operationId = state.operation_id;
        _sourceSize = size;
        _stateReason = state.reason;
        _drawDeadline = Clock::now() + std::chrono::milliseconds(state.remaining_ms);
        _stateTimer.start();
        if (groupsChanged) {
            emit detectionGroupsChanged();
        }
        if (_pending && _pending->completed && _pending->detectionGroups == _detectionGroups) {
            _finish(tr("Request completed"), true);
        }
        // A periodic snapshot with the same reason must not replace a newer request outcome.
        if (!wasWaiting && (reasonChanged || phaseChanged) && (state.reason || _feedbackFromState)) {
            _setFeedback(state.reason ? reasonText(state.reason) : QString(), state.reason != 0);
        }
        if (changed) {
            qCDebug(CvOperatorLog) << "CV state" << _runId << _mode << "remote" << _remoteAllowed
                                    << "operation" << _operationId;
            emit stateChanged();
        }
    } else if (message.msgid == MAVLINK_MSG_ID_CV_OPERATOR_RESULT &&
               message.len <= MAVLINK_MSG_ID_CV_OPERATOR_RESULT_LEN && online() && _link == link && _pending &&
               !_pending->completed) {
        mavlink_cv_operator_result_t result{};
        mavlink_msg_cv_operator_result_decode(&message, &result);
        if (result.target_system != MAVLinkProtocol::instance()->getSystemId() ||
            result.target_component != MAVLinkProtocol::getComponentId() ||
            result.run_id != _pending->runId || result.request_id != _pending->requestId) {
            return;
        }

        qCDebug(CvOperatorLog) << "CV operator result" << result.request_id << result.status << result.reason;
        switch (result.status) {
            case CV_OPERATOR_STATUS_ACCEPTED:
                _pending->accepted = true;
                _setFeedback(tr("Accepted · waiting for result"));
                emit requestChanged();
                break;
            case CV_OPERATOR_STATUS_COMPLETED:
                // The result carries no group mask. A matching snapshot can arrive before or after it.
                if (applyingDetectionGroups() && _pending->detectionGroups != _detectionGroups) {
                    _pending->completed = true;
                    _setFeedback(tr("Waiting for CV classes"));
                    break;
                }
                _finish(tr("Request completed"), true);
                break;
            case CV_OPERATOR_STATUS_REJECTED:
                _finish(applyingDetectionGroups() && result.reason == CV_OPERATOR_REASON_INVALID_STATE
                            ? tr("Rejected · detector unavailable")
                            : tr("Rejected · %1").arg(reasonText(result.reason)));
                break;
            case CV_OPERATOR_STATUS_FAILED:
                _finish(applyingDetectionGroups() && result.reason == CV_OPERATOR_REASON_INVALID_STATE
                            ? tr("Failed to apply detection classes")
                            : tr("Failed · %1").arg(reasonText(result.reason)));
                break;
            default:
                break;
        }
    }
#else
    Q_UNUSED(link)
    Q_UNUSED(message)
#endif
}

void CvOperatorController::_setFeedback(const QString& feedback, bool fromState)
{
    _feedbackFromState = fromState;
    if (_feedback != feedback) {
        _feedback = feedback;
        emit feedbackChanged();
    }
}

void CvOperatorController::_finish(const QString& feedback, bool completed)
{
    const bool hadRequest = waiting();
    const bool groupError = applyingDetectionGroups() && !completed;
    _requestTimer.stop();
    _pending.reset();
    _setFeedback(feedback);
    emit requestChanged();
    if (hadRequest) {
        emit requestFinished(completed);
    }
    if (groupError) {
        emit detectionGroupsError(feedback);
    }
}

void CvOperatorController::_offline()
{
    _stateTimer.stop();
    _detectionGroups = 0;
    emit detectionGroupsChanged();
    _prepared.reset();
    _ambiguousSelection = false;
    if (waiting()) {
        _finish(tr("CV offline · outcome unknown"));
    }
    emit stateChanged();
}
