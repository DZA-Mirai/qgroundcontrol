#include "CvOperatorControllerTest.h"

#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtTest/QTest>

#include "CvOperatorController.h"
#include "CvVideoOverlay.h"
#include "LinkInterface.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "MultiVehicleManager.h"
#include "UDPLink.h"

using namespace std::chrono_literals;

#ifdef MAVLINK_MSG_ID_CV_STATE
namespace {
constexpr quint64 kRunId = 12345678901234567890ULL;
constexpr quint64 kFrameId = 12345678901234567789ULL;
constexpr QRect kSourceBox(400, 225, 192, 108);

class TestLink final : public LinkInterface
{
public:
    explicit TestLink(SharedLinkConfigurationPtr& config) : LinkInterface(config) {}
    ~TestLink() override { _freeMavlinkChannel(); }

    bool allocate() { return _allocateMavlinkChannel(); }
    bool isConnected() const override { return true; }
    void disconnect() override {}

    std::optional<mavlink_cv_operator_request_t> takeRequest()
    {
        mavlink_message_t scratch{}, message{};
        mavlink_status_t status{}, reported{};
        for (const char byte : std::exchange(_outbound, {})) {
            if (mavlink_frame_char_buffer(&scratch, &status, static_cast<uint8_t>(byte), &message, &reported)
                    == MAVLINK_FRAMING_OK && message.msgid == MAVLINK_MSG_ID_CV_OPERATOR_REQUEST) {
                mavlink_cv_operator_request_t request{};
                mavlink_msg_cv_operator_request_decode(&message, &request);
                return request;
            }
        }
        return std::nullopt;
    }

private:
    void _writeBytes(const QByteArray& bytes) override { _outbound = bytes; }
    bool _connect() override { return true; }
    QByteArray _outbound;
};

void sendState(TestLink& link, quint32 sequence, uint8_t mode = CV_APP_STATE_SEARCH,
               bool remote = true, quint64 operation = 0, uint8_t system = 42)
{
    mavlink_message_t message{};
    mavlink_msg_cv_state_pack(system, 191, &message, kRunId, sequence, mode, remote, operation);
    emit MAVLinkProtocol::instance()->messageReceived(&link, message);
}

void sendResult(TestLink& link, quint64 request, uint8_t status, uint8_t reason = CV_OPERATOR_REASON_NONE,
                quint64 run = kRunId, int targetSystem = MAVLinkProtocol::instance()->getSystemId())
{
    mavlink_message_t message{};
    mavlink_msg_cv_operator_result_pack(42, 191, &message, run, request, status, reason,
                                        targetSystem, MAVLinkProtocol::getComponentId());
    emit MAVLinkProtocol::instance()->messageReceived(&link, message);
}

void sendObservation(TestLink& link, quint64 frame, uint8_t mode, bool overlap = false)
{
    mavlink_cv_observation_t observation{};
    observation.run_id = kRunId;
    observation.frame_id = frame;
    observation.source_width = 2720;
    observation.source_height = 1530;
    observation.mode = mode;
    observation.box_count = overlap ? 2 : 1;
    observation.boxes[0] = 400;
    observation.boxes[1] = 225;
    observation.boxes[2] = 592;
    observation.boxes[3] = 333;
    if (overlap) {
        observation.boxes[4] = 420;
        observation.boxes[5] = 230;
        observation.boxes[6] = 590;
        observation.boxes[7] = 350;
    }
    mavlink_message_t message{};
    mavlink_msg_cv_observation_encode(42, 191, &message, &observation);
    emit MAVLinkProtocol::instance()->messageReceived(&link, message);
}
}  // namespace
#endif

void CvOperatorControllerTest::_stateWithoutVideo()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    CvOperatorController controller;
    QVERIFY(!MultiVehicleManager::instance()->activeVehicle());
    QVERIFY(controller.active());

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl
        import QGroundControl.FlyView
        CvOperatorDemo { editor: null; primary: true; decoding: false }
    )", QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> panel(
        component.createWithInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)}}));
    QVERIFY2(panel, qPrintable(component.errorString()));
    const auto* mode = panel->findChild<QObject*>(QStringLiteral("cvOperatorMode"));
    const auto* access = panel->findChild<QObject*>(QStringLiteral("cvOperatorAccess"));
    const auto* manual = panel->findChild<QObject*>(QStringLiteral("cvManualRegion"));
    QVERIFY(mode && access && manual);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV offline"));
    QVERIFY(!manual->property("enabled").toBool());
    sendState(link, 0, CV_APP_STATE_SEARCH, true, 0, 43);
    QVERIFY(!controller.online());

    sendState(link, 0, CV_APP_STATE_SEARCH, false);
    QVERIFY(controller.online());
    QVERIFY(!controller.remoteControlAllowed());
    QVERIFY(access->property("visible").toBool());
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Search"));
    QVERIFY(!panel->property("canSelectSearchBox").toBool());
    sendState(link, 1, CV_APP_STATE_TRACK, false);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Track"));
    sendState(link, 0);
    QCOMPARE(controller.mode(), CvOperatorController::Track);
    sendState(link, 2, CV_APP_STATE_MANUAL, false);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Manual"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.online(), 2200);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV offline"));
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_requestWireAndOutcomes()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    sendState(link, 1);
    QVERIFY(controller.prepareSelection({kRunId, kFrameId}, 23, kSourceBox, CvOperatorController::Clock::now() + 1s));
    controller.sendSelection();
    QVERIFY(controller.waiting());
    const auto selection = link.takeRequest();
    QVERIFY(selection && selection->request_id);
    QCOMPARE(selection->run_id, kRunId);
    QCOMPARE(selection->frame_id, kFrameId);
    QCOMPARE(selection->box_index, 23);
    QCOMPARE(selection->action, CV_OPERATOR_ACTION_SELECT_SEARCH);
    QCOMPARE(selection->target_system, 42);
    QCOMPARE(selection->target_component, 191);
    QCOMPARE(selection->bbox[0], 400);
    QCOMPARE(selection->bbox[3], 333);

    const auto request = selection->request_id;
    sendResult(link, request, CV_OPERATOR_STATUS_COMPLETED, CV_OPERATOR_REASON_NONE, kRunId - 1);
    sendResult(link, request + 1, CV_OPERATOR_STATUS_COMPLETED);
    sendResult(link, request, CV_OPERATOR_STATUS_COMPLETED, CV_OPERATOR_REASON_NONE, kRunId, 0);
    QVERIFY(controller.waiting());
    sendResult(link, request, CV_OPERATOR_STATUS_ACCEPTED);
    QVERIFY(controller.waiting());
    QVERIFY(controller.feedback().contains(QStringLiteral("Accepted")));
    sendResult(link, request, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(!controller.waiting());
    QCOMPARE(controller.mode(), CvOperatorController::Search);

    sendState(link, 2, CV_APP_STATE_TRACK, true, kFrameId);
    controller.stopTrack();
    auto stop = link.takeRequest();
    QVERIFY(stop);
    QCOMPARE(stop->action, CV_OPERATOR_ACTION_STOP_TRACK);
    QCOMPARE(stop->operation_id, kFrameId);
    sendResult(link, stop->request_id, CV_OPERATOR_STATUS_REJECTED, CV_OPERATOR_REASON_INVALID_STATE);
    QVERIFY(!controller.waiting());
    QVERIFY(controller.feedback().contains(QStringLiteral("Rejected")));
    QCOMPARE(controller.mode(), CvOperatorController::Track);

    controller.stopTrack();
    stop = link.takeRequest();
    QVERIFY(stop);
    sendResult(link, stop->request_id, CV_OPERATOR_STATUS_FAILED, CV_OPERATOR_REASON_TRACKER_ERROR);
    QVERIFY(!controller.waiting());
    QVERIFY(controller.feedback().contains(QStringLiteral("Failed")));

    controller.stopTrack();
    stop = link.takeRequest();
    QVERIFY(stop && controller.waiting());
    QTimer stateTimer;
    quint32 sequence = 2;
    connect(&stateTimer, &QTimer::timeout, this, [&] {
        sendState(link, ++sequence, CV_APP_STATE_TRACK, true, kFrameId);
    });
    stateTimer.start(500);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.waiting(), 4000);
    QVERIFY(controller.online());
    QVERIFY(controller.feedback().contains(QStringLiteral("outcome unknown")));
    sendResult(link, stop->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(controller.feedback().contains(QStringLiteral("outcome unknown")));
    QCOMPARE(controller.mode(), CvOperatorController::Track);
    sendState(link, ++sequence);
    QCOMPARE(controller.mode(), CvOperatorController::Search);
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_modeGatesOverlay()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    CvVideoOverlay overlay;
    QVideoSink sink;
    overlay.setOperatorController(&controller);
    overlay.setVideoSink(&sink);
    const QImage image(1920, 1080, QImage::Format_RGB32);
    auto present = [&](quint64 id) { VideoFramePresentation::deliver(&sink, QVideoFrame(image), {{kRunId, id}}); };
    sendState(link, 0);
    sendObservation(link, kFrameId, 0);
    present(kFrameId + 1);
    QCOMPARE(overlay.rectangles().size(), 1);
    QVERIFY(overlay.prepareSearchHit(QPointF(0.05, 0.05)));
    controller.sendSelection();
    const auto selected = link.takeRequest();
    QVERIFY(selected);
    QCOMPARE(selected->frame_id, kFrameId);

    sendState(link, 1, CV_APP_STATE_TRACK, true, selected->request_id);
    QVERIFY(overlay.rectangles().isEmpty());
    sendResult(link, selected->request_id, CV_OPERATOR_STATUS_COMPLETED);
    sendObservation(link, kFrameId + 2, 1);
    present(kFrameId + 2);
    QCOMPARE(overlay.rectangles().size(), 1);
    QVERIFY(overlay.tracking());
    sendObservation(link, kFrameId + 3, 0, true);
    present(kFrameId + 3);
    QVERIFY(overlay.rectangles().isEmpty());
    sendState(link, 2);
    QCOMPARE(overlay.rectangles().size(), 2);
    QVERIFY(overlay.prepareSearchHit(QPointF(0.05, 0.05)));
    controller.sendSelection();
    QVERIFY(!link.takeRequest());
    QVERIFY(controller.feedback().contains(QStringLiteral("ambiguous")));
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

UT_REGISTER_TEST(CvOperatorControllerTest, TestLabel::Unit)
