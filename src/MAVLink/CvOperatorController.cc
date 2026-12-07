#include "CvOperatorController.h"

#include <array>
#include <utility>

#include <QtCore/QRandomGenerator>

#include "CvObservations.h"
#include "LinkInterface.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(CvOperatorLog, "Comms.CvOperator")

namespace {
constexpr auto kStateTimeoutMs = 1500;
constexpr auto kRequestTimeoutMs = 3000;

#ifdef MAVLINK_MSG_ID_CV_STATE
static_assert(static_cast<int>(CV_APP_STATE_SEARCH) == CvOperatorController::Search);
static_assert(static_cast<int>(CV_APP_STATE_TRACK) == CvOperatorController::Track);
static_assert(static_cast<int>(CV_APP_STATE_MANUAL) == CvOperatorController::Manual);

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
    connect(&_requestTimer, &QTimer::timeout, this, [this] { _finish(tr("No reply · outcome unknown")); });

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
    return online() && runId == _runId && _mode == (tracking ? Track : Search);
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
    _send(CV_OPERATOR_ACTION_SELECT_SEARCH, &*selection);
#endif
}

void CvOperatorController::stopTrack()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (remoteControlAllowed() && !waiting() && _mode == Track && _operationId != 0) {
        _send(CV_OPERATOR_ACTION_STOP_TRACK);
    }
#endif
}

void CvOperatorController::_send(uint8_t action, const Selection* selection)
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    if (!_source || !_link || !_link->isConnected() || !_link->mavlinkChannelIsSet()) {
        _offline();
        return;
    }
    quint64 requestId = QRandomGenerator::global()->generate64();
    if (requestId == 0) {
        requestId = 1;
    }

    std::array<uint16_t, 4> bbox{};
    if (selection) {
        const QRect& box = selection->box;
        bbox = {static_cast<uint16_t>(box.x()), static_cast<uint16_t>(box.y()),
                static_cast<uint16_t>(box.x() + box.width()), static_cast<uint16_t>(box.y() + box.height())};
    }
    const auto sender = static_cast<uint8_t>(MAVLinkProtocol::instance()->getSystemId());
    mavlink_message_t message{};
    mavlink_msg_cv_operator_request_pack_chan(sender, MAVLinkProtocol::getComponentId(), _link->mavlinkChannel(),
                                              &message, _runId, requestId, action, _source->first, _source->second,
                                              selection ? selection->identity.frameId : 0,
                                              selection ? 0 : _operationId, bbox.data(),
                                              selection ? static_cast<uint8_t>(selection->index) : 0);
    _pending = Pending{_runId, requestId};
    _feedback = tr("Waiting for CV reply");
    _requestTimer.start();
    qCDebug(CvOperatorLog) << "Sent CV operator request" << requestId << action << _runId
                            << (selection ? selection->identity.frameId : 0);
    _link->sendMessageThreadSafe(message);
    emit requestChanged();
#else
    Q_UNUSED(action)
    Q_UNUSED(selection)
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
        if (state.state > CV_APP_STATE_MANUAL || state.remote_control_allowed > 1 ||
            (state.operation_id && (state.state != CV_APP_STATE_TRACK || !state.remote_control_allowed)) ||
            _previousRunId == state.run_id) {
            return;
        }
        if (_hasState && state.run_id == _runId) {
            const quint32 delta = state.state_seq - _stateSeq;
            if (delta == 0 || delta >= (quint32{1} << 31)) {
                return;
            }
        } else if (_hasState) {
            _previousRunId = _runId;
            _prepared.reset();
            _ambiguousSelection = false;
            if (waiting()) {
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
        const bool changed = !online() || _runId != state.run_id || int(_mode) != state.state ||
                             _remoteAllowed != bool(state.remote_control_allowed) || _operationId != state.operation_id;
        _hasState = true;
        _runId = state.run_id;
        _stateSeq = state.state_seq;
        _mode = static_cast<Mode>(state.state);
        _remoteAllowed = state.remote_control_allowed;
        _operationId = state.operation_id;
        _stateTimer.start();
        if (changed) {
            qCDebug(CvOperatorLog) << "CV state" << _runId << _mode << "remote" << _remoteAllowed
                                    << "operation" << _operationId;
            emit stateChanged();
        }
    } else if (message.msgid == MAVLINK_MSG_ID_CV_OPERATOR_RESULT && message.len <= MAVLINK_MSG_ID_CV_OPERATOR_RESULT_LEN &&
               online() && _link == link && _pending) {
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
                _feedback = tr("Accepted · waiting for result");
                emit requestChanged();
                break;
            case CV_OPERATOR_STATUS_COMPLETED:
                _finish(tr("Request completed"));
                break;
            case CV_OPERATOR_STATUS_REJECTED:
                _finish(tr("Rejected · %1").arg(reasonText(result.reason)));
                break;
            case CV_OPERATOR_STATUS_FAILED:
                _finish(tr("Failed · %1").arg(reasonText(result.reason)));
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

void CvOperatorController::_finish(const QString& feedback)
{
    _requestTimer.stop();
    _pending.reset();
    _feedback = feedback;
    emit requestChanged();
}

void CvOperatorController::_offline()
{
    _stateTimer.stop();
    _prepared.reset();
    _ambiguousSelection = false;
    if (waiting()) {
        _finish(tr("CV offline · outcome unknown"));
    }
    emit stateChanged();
}
