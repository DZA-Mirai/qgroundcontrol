#include "CvMavlinkTest.h"

#include <QtCore/QDebug>
#include <QtCore/QPointer>
#include <QtCore/QRandomGenerator>
#include <QtCore/QStringList>

#include "LinkInterface.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(CvMavlinkTestLog, "Comms.CvMavlinkTest")

namespace {
constexpr char kEnvironmentVariable[] = "QGC_CV_MAVLINK_TEST";
constexpr uint32_t kTestValue = 0xa1b2c3d4;

class TestPeer : public QObject
{
public:
    TestPeer(MAVLinkProtocol* protocol, uint8_t systemId, uint8_t componentId)
        : QObject(protocol), _protocol(protocol), _systemId(systemId), _componentId(componentId)
    {
        (void) connect(protocol, &MAVLinkProtocol::messageReceived, this, &TestPeer::_receive);
    }

private:
    void _receive(LinkInterface* link, const mavlink_message_t& message)
    {
        if (message.sysid != _systemId || message.compid != _componentId ||
            (message.msgid != MAVLINK_MSG_ID_CV_TEST_OBSERVATION && message.msgid != MAVLINK_MSG_ID_CV_TEST_RESPONSE) ||
            !link || !link->isConnected()) {
            return;
        }

        const auto config = link->linkConfiguration();
        if (config->type() != LinkConfiguration::TypeUdp || config->name() != QStringLiteral("CV MAVLink PoC")) {
            return;
        }

        if (message.msgid == MAVLINK_MSG_ID_CV_TEST_OBSERVATION) {
            mavlink_cv_test_observation_t observation{};
            mavlink_msg_cv_test_observation_decode(&message, &observation);
            if (observation.sample_count > MAVLINK_MSG_CV_TEST_OBSERVATION_FIELD_SAMPLES_LEN) {
                return;
            }

            QStringList samples;
            for (const uint16_t sample : observation.samples) {
                samples.append(QString::number(sample));
            }
            qCDebug(CvMavlinkTestLog).noquote().nospace()
                << "CV MAVLink PoC: observation run_id=" << static_cast<quint64>(observation.run_id)
                << " frame_id=" << static_cast<quint64>(observation.frame_id)
                << " result_seq=" << observation.result_seq << " sample_count=" << observation.sample_count
                << " samples=[" << samples.join(u',') << ']';

            if (!_requestSent) {
                _sendRequest(link);
            }
        } else if (_pendingLink == link) {
            mavlink_cv_test_response_t response{};
            mavlink_msg_cv_test_response_decode(&message, &response);
            if (response.target_system != _requestSystem ||
                response.target_component != MAVLinkProtocol::getComponentId() || response.request_id != _requestId ||
                response.test_value != kTestValue) {
                return;
            }

            _pendingLink.clear();
            qCDebug(CvMavlinkTestLog).nospace()
                << "CV MAVLink PoC: response request_id=" << response.request_id
                << " test_value=" << response.test_value << " status=" << response.status;
        }
    }

    void _sendRequest(LinkInterface* link)
    {
        _requestSent = true;
        _pendingLink = link;
        _requestId = QRandomGenerator::global()->generate();
        _requestSystem = static_cast<uint8_t>(_protocol->getSystemId());

        mavlink_message_t request{};
        (void) mavlink_msg_cv_test_request_pack_chan(_requestSystem, MAVLinkProtocol::getComponentId(),
                                                     link->mavlinkChannel(), &request, _requestId, _systemId,
                                                     _componentId, kTestValue);
        link->sendMessageThreadSafe(request);
        qCDebug(CvMavlinkTestLog).nospace()
            << "CV MAVLink PoC: request request_id=" << _requestId << " test_value=" << kTestValue;
    }

    MAVLinkProtocol* const _protocol;
    const uint8_t _systemId;
    const uint8_t _componentId;
    bool _requestSent = false;
    QPointer<LinkInterface> _pendingLink;
    uint32_t _requestId = 0;
    uint8_t _requestSystem = 0;
};
}  // namespace

bool CvMavlinkTest::isEnabled()
{
    return !qEnvironmentVariableIsEmpty(kEnvironmentVariable);
}

void CvMavlinkTest::init()
{
    const QString setting = qEnvironmentVariable(kEnvironmentVariable);
    if (setting.isEmpty()) {
        return;
    }

    const QStringList source = setting.split(u':');
    bool systemOk = false;
    bool componentOk = false;
    const uint systemId = source.value(0).toUInt(&systemOk);
    const uint componentId = source.value(1).toUInt(&componentOk);
    auto* const protocol = MAVLinkProtocol::instance();
    if (source.size() != 2 || !systemOk || !componentOk || systemId < 1 || systemId > 255 || componentId < 1 ||
        componentId > 255 || systemId == static_cast<uint>(protocol->getSystemId())) {
        qCWarning(CvMavlinkTestLog)
            << "CV MAVLink PoC expects QGC_CV_MAVLINK_TEST=<sysid>:<compid> with a distinct system ID";
        return;
    }

    (void) new TestPeer(protocol, static_cast<uint8_t>(systemId), static_cast<uint8_t>(componentId));
}
