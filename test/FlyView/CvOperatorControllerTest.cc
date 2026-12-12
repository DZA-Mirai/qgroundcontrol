#include "CvOperatorControllerTest.h"

#include <QtCore/QScopeGuard>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include "ColoredSvgImageProvider.h"
#include "CvManualEditor.h"
#include "CvOperatorController.h"
#include "CvVideoOverlay.h"
#include "Fact.h"
#include "LinkInterface.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"
#include "MultiVehicleManager.h"
#include "SettingsManager.h"
#include "UDPLink.h"
#include "VideoManager.h"
#include "VideoSettings.h"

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

void sendState(TestLink& link, quint32 sequence, uint8_t mode = CV_APP_STATE_SEARCH, bool remote = true,
               quint64 operation = 0, uint8_t system = 42, const QSize& size = {}, quint32 remaining = 0,
               uint8_t reason = CV_OPERATOR_REASON_NONE, uint16_t groups = 0, quint64 run = kRunId)
{
    mavlink_message_t message{};
    mavlink_msg_cv_state_pack(system, 191, &message, run, sequence, mode, remote, operation, remaining,
                              size.isEmpty() ? 0 : size.width(), size.isEmpty() ? 0 : size.height(), reason, groups);
    emit MAVLinkProtocol::instance()->messageReceived(&link, message);
}

void sendGroupState(TestLink& link, quint32 sequence, uint16_t groups, quint64 run = kRunId)
{
    sendState(link, sequence, CV_APP_STATE_SEARCH, true, 0, 42, {}, 0, CV_OPERATOR_REASON_NONE, groups, run);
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
    QVERIFY(panel->setProperty("decoding", true));
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV offline"));
    QVERIFY(!manual->property("enabled").toBool());
    QVERIFY(panel->setProperty("decoding", false));
    sendState(link, 0, CV_APP_STATE_SEARCH, true, 0, 43);
    QVERIFY(!controller.online());

    const QSize size(160, 120);
    sendState(link, 0, CV_APP_STATE_SEARCH, true, 0, 42, size);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Search"));
    QVERIFY(!manual->property("enabled").toBool());
    QVERIFY(panel->setProperty("decoding", true));
    QVERIFY(manual->property("enabled").toBool());
    sendState(link, 1, CV_APP_STATE_SEARCH, false, 0, 42, size);
    QVERIFY(controller.online());
    QVERIFY(!controller.remoteControlAllowed());
    QVERIFY(access->property("visible").toBool());
    QCOMPARE(access->property("text").toString(), QStringLiteral("Local preview has control"));
    QVERIFY(!manual->property("enabled").toBool());
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Search"));
    QVERIFY(!panel->property("canSelectSearchBox").toBool());
    sendState(link, 2, CV_APP_STATE_TRACK, false);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Track"));
    sendState(link, 0);
    QCOMPARE(controller.mode(), CvOperatorController::Track);
    sendState(link, 3, CV_APP_STATE_MANUAL, false);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Manual"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.online(), 2200);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV offline"));
    QVERIFY(!access->property("visible").toBool());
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
    QCOMPARE(selection->detection_groups, 0);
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
    QCOMPARE(stop->detection_groups, 0);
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

void CvOperatorControllerTest::_feedbackPresentation()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl.FlyView
        CvOperatorDemo { editor: null; primary: true; decoding: true }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QObject> panel(
        component.createWithInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)}}));
    QVERIFY2(panel, qPrintable(component.errorString()));
    const auto* feedback = panel->findChild<QObject*>(QStringLiteral("cvOperatorFeedback"));
    const auto* mode = panel->findChild<QObject*>(QStringLiteral("cvOperatorMode"));
    QVERIFY(feedback && mode);
    const auto text = [feedback] { return feedback->property("text").toString(); };

    const QSize size(160, 120);
    quint32 sequence = 0;
    quint64 operation = kFrameId;
    const auto sendManualFailed = [&] {
        sendState(link, ++sequence, CV_APP_STATE_MANUAL_FAILED, true, operation, 42, size, 0,
                  CV_OPERATOR_REASON_REPLAY_ERROR);
    };
    sendManualFailed();
    QCOMPARE(text(), QStringLiteral("Manual tracking failed"));
    controller.retryManual();
    const auto rejected = link.takeRequest();
    QVERIFY(rejected);
    QCOMPARE(text(), QStringLiteral("Waiting for CV reply"));
    sendManualFailed();
    sendResult(link, rejected->request_id, CV_OPERATOR_STATUS_REJECTED, CV_OPERATOR_REASON_INVALID_STATE);
    QCOMPARE(text(), QStringLiteral("Rejected · CV mode or tracking operation changed"));
    sendManualFailed();
    QCOMPARE(text(), QStringLiteral("Rejected · CV mode or tracking operation changed"));

    controller.retryManual();
    const auto unanswered = link.takeRequest();
    QVERIFY(unanswered);
    QTimer refreshState;
    connect(&refreshState, &QTimer::timeout, this, sendManualFailed);
    refreshState.start(400);
    QTRY_COMPARE_WITH_TIMEOUT(text(), QStringLiteral("No reply · outcome unknown"), 4000);
    refreshState.stop();
    QVERIFY(controller.online());
    sendResult(link, unanswered->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QCOMPARE(text(), QStringLiteral("No reply · outcome unknown"));

    controller.retryManual();
    const auto completed = link.takeRequest();
    QVERIFY(completed);
    sendResult(link, completed->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QCOMPARE(text(), QStringLiteral("Request completed"));
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Manual failed"));
    operation = completed->request_id;
    sendState(link, ++sequence, CV_APP_STATE_MANUAL, true, operation, 42, size);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Manual"));
    QCOMPARE(text(), QStringLiteral("Request completed"));

    sendState(link, ++sequence, CV_APP_STATE_MANUAL_REFINE, true, operation, 42, size);
    QVERIFY(controller.confirmLive({kRunId, kFrameId}, kSourceBox));
    const auto confirm = link.takeRequest();
    QVERIFY(confirm);
    sendResult(link, confirm->request_id, CV_OPERATOR_STATUS_ACCEPTED);
    sendState(link, ++sequence, CV_APP_STATE_MANUAL_CATCHUP, true, operation, 42, size);
    QCOMPARE(text(), QStringLiteral("Accepted · waiting for result"));
    sendResult(link, confirm->request_id, CV_OPERATOR_STATUS_FAILED, CV_OPERATOR_REASON_REPLAY_ERROR);
    QCOMPARE(text(), QStringLiteral("Failed · Manual tracking failed"));
    sendManualFailed();
    QCOMPARE(text(), QStringLiteral("Manual tracking failed"));
    sendState(link, ++sequence);
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV · Search"));
    QVERIFY(text().isEmpty());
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

void CvOperatorControllerTest::_manualEditorExchange()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    const QSize size(160, 120);
    sendState(link, 0, CV_APP_STATE_SEARCH, true, 0, 42, size);
    controller.enterManual();
    const auto enter = link.takeRequest();
    QVERIFY(enter);
    QCOMPARE(enter->action, CV_OPERATOR_ACTION_ENTER_MANUAL);
    QCOMPARE(enter->detection_groups, 0);
    const auto operation = enter->request_id;
    sendResult(link, operation, CV_OPERATOR_STATUS_COMPLETED);
    sendState(link, 1, CV_APP_STATE_MANUAL, true, operation, 42, size);
    QCOMPARE(controller.mode(), CvOperatorController::Manual);

    QQuickWindow window;
    QVideoSink live;
    QVideoSink frozen;
    CvManualEditor editor;
    editor.setController(&controller);
    editor.setVideoWindow(&window);
    editor.setLiveSink(&live);
    editor.setFrozenSink(&frozen);
    editor.setViewport(QRectF(0, 0, 160, 120));
    editor.setContentRect(editor.viewport());
    const QImage image(size, QImage::Format_RGB32);
    auto present = [&](quint64 frame) {
        VideoFramePresentation::deliver(&live, QVideoFrame(image), {{kRunId, frame}});
        emit window.afterSynchronizing();
    };
    present(kFrameId);
    QVERIFY(!editor.frozen());
    QVERIFY(editor.beginDrag(QPointF(20, 24), 4));
    editor.drag(QPointF(80, 64));
    editor.endDrag();
    QVERIFY(editor.frozen() && frozen.videoFrame().isValid());
    QVERIFY(!editor.canConfirm());
    const auto begin = link.takeRequest();
    QVERIFY(begin);
    QCOMPARE(begin->action, CV_OPERATOR_ACTION_BEGIN_MANUAL);
    QCOMPARE(begin->operation_id, operation);
    QCOMPARE(begin->frame_id, kFrameId);
    sendState(link, 2, CV_APP_STATE_MANUAL_DRAW, true, operation, 42, size, 10000);
    sendResult(link, begin->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(editor.canConfirm());
    QVERIFY(editor.remainingMs() > 9000);
    QVERIFY(editor.submitDraw());
    const auto done = link.takeRequest();
    QVERIFY(done);
    QCOMPARE(done->action, CV_OPERATOR_ACTION_SAVE_TEMPLATE);
    QCOMPARE(done->bbox[0], 20);
    QCOMPARE(done->bbox[2], 80);
    QVERIFY(editor.frozen());
    sendState(link, 3, CV_APP_STATE_MANUAL_REFINE, true, operation, 42, size);
    sendResult(link, done->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(!editor.frozen() && !frozen.videoFrame().isValid());
    QVERIFY(!editor.beginRefine(QPointF(40, 40)));  // The frozen frame cannot seed replay.
    present(kFrameId + 5);
    QVERIFY(editor.beginRefine(QPointF(40, 40)));
    editor.moveRefine(QPointF(46, 45));
    editor.endRefine();
    QVERIFY(!controller.waiting() && !editor.refineHolding());
    QVERIFY(!link.takeRequest());
    QVERIFY(editor.beginRefine(QPointF(46, 45)));
    QTRY_VERIFY_WITH_TIMEOUT(controller.waiting(), 1300);
    const auto confirm = link.takeRequest();
    QVERIFY(confirm);
    QCOMPARE(confirm->action, CV_OPERATOR_ACTION_CONFIRM_LIVE);
    QCOMPARE(confirm->frame_id, kFrameId + 5);
    QCOMPARE(confirm->bbox[0], 26);
    QCOMPARE(confirm->bbox[2] - confirm->bbox[0], 60);
    QCOMPARE(confirm->bbox[3] - confirm->bbox[1], 40);
    sendResult(link, confirm->request_id, CV_OPERATOR_STATUS_ACCEPTED);
    sendState(link, 4, CV_APP_STATE_MANUAL_CATCHUP, true, operation, 42, size);
    QVERIFY(controller.interruptible());
    controller.retryManual();
    const auto retry = link.takeRequest();
    QVERIFY(retry);
    QCOMPARE(retry->action, CV_OPERATOR_ACTION_CANCEL_MANUAL);
    sendState(link, 5, CV_APP_STATE_MANUAL, true, retry->request_id, 42, size);
    sendResult(link, retry->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(editor.displayBox().isEmpty());
    QVERIFY(editor.beginDrag(QPointF(35, 35), 4));
    const auto second = link.takeRequest();
    QVERIFY(second);
    sendState(link, 6, CV_APP_STATE_MANUAL_DRAW, true, retry->request_id, 42, size, 30);
    sendResult(link, second->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QTRY_VERIFY_WITH_TIMEOUT(!editor.frozen(), 450);
    QVERIFY(!frozen.videoFrame().isValid());
    controller.exitManual();
    const auto exit = link.takeRequest();
    QVERIFY(exit);
    QCOMPARE(exit->action, CV_OPERATOR_ACTION_EXIT_MANUAL);
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_editorContextLoss_data()
{
    QTest::addColumn<QString>("contextLoss");
    QTest::newRow("decoding stops") << QStringLiteral("video");
    QTest::newRow("video source changes") << QStringLiteral("source");
    QTest::newRow("video moves to PIP") << QStringLiteral("pip");
    QTest::newRow("CV state goes offline") << QStringLiteral("offline");
}

void CvOperatorControllerTest::_editorContextLoss()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    QFETCH(QString, contextLoss);
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    const QSize size(160, 120);
    const quint64 operation = kFrameId;
    sendState(link, 0, CV_APP_STATE_MANUAL, true, operation, 42, size);

    QQuickWindow window;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QGroundControl
        import QGroundControl.FlyView
        Item {
            id: root
            width: 480
            height: 360
            required property CvOperatorController controller
            property bool primaryVideo: true
            property bool decoding: true

            FlightDisplayViewVideoOutput {
                id: video
                anchors.fill: parent
                showCvOverlay: true
                cvController: root.controller
                cvDrawingEnabled: panel.drawingEnabled
                cvRefiningEnabled: panel.refiningEnabled
            }
            CvOperatorDemo {
                id: panel
                anchors.horizontalCenter: parent.horizontalCenter
                editor: video.cvEditor
                primary: root.primaryVideo
                decoding: root.decoding
                controller: root.controller
            }
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QQuickItem> view(qobject_cast<QQuickItem*>(
        component.createWithInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)}})));
    QVERIFY2(view, qPrintable(component.errorString()));
    auto* const video = view->findChild<QQuickItem*>(QStringLiteral("videoContent"));
    auto* const panel = view->findChild<QQuickItem*>(QStringLiteral("cvOperatorPanel"));
    QVERIFY(video && panel);
    auto* const editor = video->property("cvEditor").value<CvManualEditor*>();
    auto* const live = video->property("videoSink").value<QVideoSink*>();
    QVERIFY(editor && live && editor->frozenSink());
    const QPointer<QVideoSink> frozen = editor->frozenSink();
    auto* const search = panel->findChild<QObject*>(QStringLiteral("cvSearchMode"));
    const auto* confirm = panel->findChild<QObject*>(QStringLiteral("cvConfirmRegion"));
    const auto* hint = panel->findChild<QObject*>(QStringLiteral("cvEditorHint"));
    QVERIFY(search && confirm && hint);
    view->setParentItem(window.contentItem());
    window.resize(480, 360);
    window.show();
    QTRY_VERIFY(window.isExposed());
    editor->setVideoWindow(&window);
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::red);
    const QVideoFrame frame(image);
    VideoFramePresentation::deliver(live, frame, {{kRunId, kFrameId}});
    QTRY_COMPARE(editor->visibleVideo(), QRectF(0, 0, 480, 360));
    emit window.afterSynchronizing();
    QVERIFY(editor->beginDrag(QPointF(30, 60), 4));
    editor->drag(QPointF(120, 150));
    editor->endDrag();
    QVERIFY(editor->frozen() && frozen->videoFrame().isValid());
    QVERIFY(!editor->displayBox().isEmpty());
    const auto begin = link.takeRequest();
    QVERIFY(begin);
    sendState(link, 1, CV_APP_STATE_MANUAL_DRAW, true, operation, 42, size, 10000);
    sendResult(link, begin->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(editor->submitDraw());
    const auto done = link.takeRequest();
    QVERIFY(done && done->action == CV_OPERATOR_ACTION_SAVE_TEMPLATE);

    if (contextLoss == QStringLiteral("video")) {
        QVERIFY(view->setProperty("decoding", false));
        QVERIFY(!VideoManager::instance()->decoding());
        emit VideoManager::instance() -> decodingChanged();
    } else if (contextLoss == QStringLiteral("source")) {
        emit VideoManager::instance() -> isStreamSourceChanged();
    } else if (contextLoss == QStringLiteral("pip")) {
        QVERIFY(view->setProperty("primaryVideo", false));
    } else {
        emit link.disconnected();
        QVERIFY(!controller.online());
    }
    QVERIFY(!editor->frozen());
    QVERIFY(!frozen || !frozen->videoFrame().isValid());
    QVERIFY(editor->displayBox().isEmpty());
    QVERIFY(!editor->hasDraft());
    QCOMPARE(editor->remainingMs(), 0);
    QVERIFY(!editor->refineHolding());
    QVERIFY(!panel->property("drawingEnabled").toBool());
    QVERIFY(!confirm->property("visible").toBool());
    QVERIFY(!hint->property("visible").toBool());
    QCOMPARE(live->videoFrame(), frame);
    QVERIFY(!link.takeRequest());

    sendState(link, 2, CV_APP_STATE_MANUAL_REFINE, true, operation, 42, size);
    sendResult(link, done->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(view->setProperty("decoding", true));
    QVERIFY(view->setProperty("primaryVideo", true));
    image.fill(Qt::blue);
    const QVideoFrame freshFrame(image);
    VideoFramePresentation::deliver(live, freshFrame, {{kRunId, kFrameId + 1}});
    emit window.afterSynchronizing();
    QVERIFY(!editor->frozen());
    QVERIFY(editor->displayBox().isEmpty());
    QVERIFY(!panel->property("refiningEnabled").toBool());
    QVERIFY(hint->property("visible").toBool());
    QCOMPARE(hint->property("text").toString(), QStringLiteral("Editor unavailable · choose Search to exit Manual"));
    QVERIFY(search->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(search, "clicked"));
    const auto exit = link.takeRequest();
    QVERIFY(exit && exit->action == CV_OPERATOR_ACTION_EXIT_MANUAL && exit->operation_id == operation);
    sendState(link, 3);
    sendResult(link, exit->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(!hint->property("visible").toBool());
    QVERIFY(!editor->hasDraft());
    QCOMPARE(live->videoFrame(), freshFrame);
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_zonePresentation()
{
#ifdef MAVLINK_MSG_ID_CV_SEARCH_ZONE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    CvOperatorController controller;
    QQuickWindow window;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl
        import QGroundControl.FlyView
        FlightDisplayViewVideoOutput { width: 960; height: 600; showCvOverlay: true }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> output(
        component.createWithInitialProperties({{QStringLiteral("cvController"), QVariant::fromValue(&controller)}}));
    QVERIFY2(output, qPrintable(component.errorString()));
    auto* sink = output->property("videoSink").value<QVideoSink*>();
    auto* outline = output->findChild<QQuickItem*>(QStringLiteral("cvSearchZoneOutline"));
    auto* overlay = output->findChild<CvVideoOverlay*>();
    QVERIFY(sink && outline && overlay);
    window.resize(1100, 600);
    auto* videoItem = qobject_cast<QQuickItem*>(output.data());
    QVERIFY(videoItem);
    videoItem->setParentItem(window.contentItem());
    window.show();
    auto* video = SettingsManager::instance()->videoSettings();
    auto* boxes = video->showCvOverlay();
    auto* zone = video->showCvSearchZone();
    auto* fit = video->videoFit();
    const auto restore =
        qScopeGuard([boxes, zone, fit, b = boxes->rawValue(), z = zone->rawValue(), f = fit->rawValue()] {
            boxes->setRawValue(b);
            zone->setRawValue(z);
            fit->setRawValue(f);
        });
    fit->setRawValue(1);
    zone->setRawValue(true);
    boxes->setRawValue(false);
    sendState(link, 0);
    const uint16_t bbox[] = {960, 565, 1760, 965};
    mavlink_message_t message{};
    constexpr quint64 frame = kFrameId + 500;
    mavlink_msg_cv_search_zone_pack(42, 191, &message, kRunId, frame + 1, 2720, 1530, bbox);
    emit MAVLinkProtocol::instance() -> messageReceived(&link, message);
    const QImage image(1920, 1080, QImage::Format_RGB32);
    VideoFramePresentation::deliver(sink, QVideoFrame(image), {{kRunId, frame}});
    QVERIFY(outline->isVisible());
    QTRY_COMPARE(outline->property("outline").toRectF(), QRectF(280, 200, 400, 200));
    sendObservation(link, frame, 0);
    QVERIFY(!overlay->rectangles().isEmpty());
    QVERIFY(!outline->parentItem()->property("showObservations").toBool());
    zone->setRawValue(false);
    boxes->setRawValue(true);
    QVERIFY(!outline->isVisible());
    QVERIFY(outline->parentItem()->property("showObservations").toBool());
    zone->setRawValue(true);
    output->setProperty("width", 1100);
    fit->setRawValue(2);
    QTRY_VERIFY(outline->property("outline").toRectF() != QRectF(280, 200, 400, 200));
    const auto rect = output->property("contentRect").toRectF();
    const auto normalized = overlay->searchZone();
    const auto expected = QRectF(rect.x() + normalized.x() * rect.width(), rect.y() + normalized.y() * rect.height(),
                                 normalized.width() * rect.width(), normalized.height() * rect.height());
    QCOMPARE(outline->property("outline").toRectF(), expected);
    sendState(link, 1, CV_APP_STATE_MANUAL, true, kFrameId);
    QVERIFY(!outline->isVisible());
    sendState(link, 2, CV_APP_STATE_TRACK, true, kFrameId);
    QVERIFY(!outline->isVisible());
    sendState(link, 3);
    QVERIFY(outline->isVisible());
    QTimer keepStateFresh;
    quint32 stateSeq = 3;
    connect(&keepStateFresh, &QTimer::timeout, this, [&] { sendState(link, ++stateSeq); });
    keepStateFresh.start(300);
    QTRY_VERIFY_WITH_TIMEOUT(!outline->isVisible(), 2300);
    QVERIFY(controller.online());
#else
    QSKIP("CV search zone messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_classSelection()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    QVERIFY(!MultiVehicleManager::instance()->activeVehicle());
    QQuickWindow window;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    engine.addImageProvider(QLatin1String(ColoredSvgImageProvider::ProviderId), new ColoredSvgImageProvider());
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QGroundControl
        import QGroundControl.FlyView
        MouseArea {
            id: surface
            width: 640
            height: 800
            property int clicks: 0
            required property CvOperatorController controller
            onClicked: ++clicks
            CvClassSelector { controller: surface.controller }
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QQuickItem> view(qobject_cast<QQuickItem*>(
        component.createWithInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)}})));
    QVERIFY2(view, qPrintable(component.errorString()));
    view->setParentItem(window.contentItem());
    window.resize(640, 800);
    window.show();
    QTRY_VERIFY(window.isExposed());

    auto* const button = view->findChild<QQuickItem*>(QStringLiteral("cvClassSelector"));
    auto* const panel = view->findChild<QObject*>(QStringLiteral("cvClassPanel"));
    QVERIFY(button && panel);
    const auto click = [&window](QQuickItem* item) {
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene(item->boundingRect().center()).toPoint());
    };
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Offline"));
    click(button);
    QTRY_VERIFY(panel->property("opened").toBool());
    auto* const all = view->findChild<QQuickItem*>(QStringLiteral("cvAll"));
    auto* const apply = view->findChild<QQuickItem*>(QStringLiteral("cvApply"));
    QVERIFY(all && apply);
    const auto groupBox = [all](const QString& name) -> QQuickItem* {
        for (auto* item : all->parentItem()->childItems()) {
            if (item->objectName() == name) {
                return item;
            }
        }
        return nullptr;
    };
    auto* const person = groupBox(QStringLiteral("cvGroupPERSON"));
    auto* const car = groupBox(QStringLiteral("cvGroupCAR"));
    QVERIFY(person && car);
    QTRY_VERIFY(person->y() >= all->height() && all->width() > 0);
    click(person);
    QVERIFY(!apply->isEnabled());
    sendGroupState(link, 1, 0);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Unavailable"));
    QVERIFY(!apply->isEnabled());
    sendGroupState(link, 2, CV_DETECTION_GROUP_CAR);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Car"));
    QVERIFY(car->property("checked").toBool());
    QVERIFY(!person->property("checked").toBool());
    QVERIFY(!apply->isEnabled());
    click(all);
    QVERIFY(all->property("checked").toBool());
    QCOMPARE(panel->property("draft").toStringList().size(), 11);
    click(person);
    QVERIFY(!all->property("checked").toBool());
    click(person);
    QVERIFY(all->property("checked").toBool());
    click(all);
    QVERIFY(!apply->isEnabled());
    QVERIFY(panel->property("draft").toStringList().isEmpty());
    click(person);
    click(car);
    sendGroupState(link, 3, CV_DETECTION_GROUP_CAR);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Car"));
    QVERIFY(apply->isEnabled());
    QVERIFY(!link.takeRequest());
    click(apply);
    QTRY_VERIFY(!panel->property("visible").toBool());
    const auto pair = link.takeRequest();
    QVERIFY(pair);
    QCOMPARE(pair->detection_groups, CV_DETECTION_GROUP_PERSON | CV_DETECTION_GROUP_CAR);
    QVERIFY(button->property("applying").toBool());
    QCOMPARE(button->property("appliedSelection").toStringList(), QStringList({"CAR"}));
    click(button);
    QTRY_VERIFY(panel->property("opened").toBool());
    click(all);
    QVERIFY(!apply->isEnabled());
    QTest::keyClick(&window, Qt::Key_Escape);
    QTRY_VERIFY(!panel->property("visible").toBool());
    sendResult(link, pair->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(button->property("applying").toBool());
    QCOMPARE(button->property("appliedSelection").toStringList(), QStringList({"CAR"}));
    sendGroupState(link, 4, pair->detection_groups);
    QVERIFY(!button->property("applying").toBool());
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: 2 selected"));
    click(button);
    QTRY_VERIFY(panel->property("opened").toBool());
    QVERIFY(person->property("checked").toBool() && car->property("checked").toBool());
    click(car);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(600, 750));
    QTRY_VERIFY(!panel->property("visible").toBool());
    click(button);
    QTRY_VERIFY(panel->property("opened").toBool());
    QVERIFY(car->property("checked").toBool());
    click(car);
    click(apply);
    QTRY_VERIFY(!panel->property("visible").toBool());
    const auto single = link.takeRequest();
    QVERIFY(single);
    QCOMPARE(single->detection_groups, CV_DETECTION_GROUP_PERSON);
    sendGroupState(link, 5, CV_DETECTION_GROUP_PERSON);
    QVERIFY(controller.waiting());
    QCOMPARE(button->property("appliedSelection").toStringList(), QStringList({"PERSON"}));
    sendResult(link, single->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Person"));
    sendGroupState(link, 6, CV_DETECTION_GROUP_SHIP);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: Ship"));
    click(button);
    QTRY_VERIFY(panel->property("opened").toBool());
    auto* const ship = groupBox(QStringLiteral("cvGroupSHIP"));
    QVERIFY(ship && ship->property("checked").toBool());
    click(all);
    click(apply);
    QTRY_VERIFY(!panel->property("visible").toBool());
    const auto full = link.takeRequest();
    QVERIFY(full);
    QCOMPARE(full->detection_groups, 0x07FF);
    sendGroupState(link, 7, full->detection_groups);
    sendResult(link, full->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QCOMPARE(button->property("text").toString(), QStringLiteral("Classes: All"));
    QCOMPARE(controller.detectionGroups(), button->property("availableGroups").toStringList());
    QCOMPARE(view->property("clicks").toInt(), 0);
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_detectionGroupRequests()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    const QStringList groups{"PERSON",     "CAR",        "TRUCK", "BUILDING", "AIRPLANE", "TRAIN",
                             "MOTORCYCLE", "HELICOPTER", "TANK",  "BOAT",     "SHIP"};
    QVERIFY(!controller.setDetectionGroups(groups));
    sendGroupState(link, 1, 0);
    QVERIFY(controller.detectionGroups().isEmpty());
    QVERIFY(!controller.setDetectionGroups(groups));
    sendGroupState(link, 2, 0x8002);
    QVERIFY(controller.detectionGroups().isEmpty());
    QVERIFY(!controller.setDetectionGroups(groups));
    sendState(link, 3, CV_APP_STATE_SEARCH, false, 0, 42, {}, 0, 0, CV_DETECTION_GROUP_CAR);
    QCOMPARE(controller.detectionGroups(), QStringList({"CAR"}));
    QVERIFY(!controller.setDetectionGroups(groups));

    quint32 sequence = 4;
    const auto track = [&](uint16_t mask) {
        sendState(link, sequence++, CV_APP_STATE_TRACK, true, kFrameId, 42, {}, 0, 0, mask);
    };
    track(CV_DETECTION_GROUP_CAR);
    QVERIFY(!controller.setDetectionGroups({}));
    QVERIFY(!controller.setDetectionGroups({"CAR"}));
    QVERIFY(!controller.setDetectionGroups({"CAR", "ALL"}));
    QVERIFY(!link.takeRequest());
    for (qsizetype i = 0; i < groups.size(); ++i) {
        const QStringList selection{groups.at(i)};
        QVERIFY(controller.setDetectionGroups(selection));
        const auto request = link.takeRequest();
        QVERIFY(request && request->request_id);
        QCOMPARE(request->run_id, kRunId);
        QCOMPARE(request->target_system, 42);
        QCOMPARE(request->target_component, 191);
        QCOMPARE(request->action, CV_OPERATOR_ACTION_SET_DETECTION_GROUPS);
        QCOMPARE(request->detection_groups, 1U << i);
        QCOMPARE(request->frame_id, 0);
        QCOMPARE(request->operation_id, 0);
        QCOMPARE(request->box_index, 0);
        for (int j = 0; j < 4; ++j) {
            QCOMPARE(request->bbox[j], 0);
        }
        QVERIFY(!controller.setDetectionGroups(groups));
        QVERIFY(!link.takeRequest());
        sendResult(link, request->request_id, CV_OPERATOR_STATUS_COMPLETED);
        QVERIFY(controller.applyingDetectionGroups());
        track(request->detection_groups);
        QVERIFY(!controller.waiting());
        QCOMPARE(controller.detectionGroups(), selection);
        QCOMPARE(controller.mode(), CvOperatorController::Track);
        QCOMPARE(controller.operationId(), kFrameId);
    }
    sendState(link, sequence++, CV_APP_STATE_MANUAL, true, kFrameId, 42, {}, 0, 0, CV_DETECTION_GROUP_SHIP);
    QSignalSpy errors(&controller, &CvOperatorController::detectionGroupsError);
    for (const auto status : {CV_OPERATOR_STATUS_REJECTED, CV_OPERATOR_STATUS_FAILED}) {
        QVERIFY(controller.setDetectionGroups(groups));
        const auto request = link.takeRequest();
        QVERIFY(request);
        sendResult(link, request->request_id, status, CV_OPERATOR_REASON_INVALID_STATE);
        QVERIFY(!controller.waiting());
        QCOMPARE(errors.size(), 1);
        QCOMPARE(errors.takeFirst().first().toString(), controller.feedback());
        QVERIFY(controller.feedback().contains(status == CV_OPERATOR_STATUS_REJECTED ? QStringLiteral("Rejected")
                                                                                     : QStringLiteral("Failed")));
        QCOMPARE(controller.detectionGroups(), QStringList({"SHIP"}));
        QVERIFY(controller.manualSession());
        QCOMPARE(controller.operationId(), kFrameId);
    }
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_detectionGroupSync()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    sendGroupState(link, 0xFFFFFFFE, CV_DETECTION_GROUP_SHIP);
    QVERIFY(!link.takeRequest());
    QVERIFY(controller.setDetectionGroups({"CAR"}));
    const auto request = link.takeRequest();
    QVERIFY(request);
    sendResult(link, request->request_id, CV_OPERATOR_STATUS_COMPLETED);
    sendGroupState(link, 0xFFFFFFFE, CV_DETECTION_GROUP_CAR);
    sendGroupState(link, 0xFFFFFFFD, CV_DETECTION_GROUP_CAR);
    QVERIFY(controller.waiting());
    QCOMPARE(controller.detectionGroups(), QStringList({"SHIP"}));
    sendGroupState(link, 0, CV_DETECTION_GROUP_CAR);
    QVERIFY(!controller.waiting());
    sendGroupState(link, 0xFFFFFFFF, CV_DETECTION_GROUP_SHIP);
    QCOMPARE(controller.detectionGroups(), QStringList({"CAR"}));

    QVERIFY(controller.setDetectionGroups({"TRAIN"}));
    const auto interrupted = link.takeRequest();
    QVERIFY(interrupted);
    emit link.disconnected();
    QVERIFY(!controller.waiting() && !controller.online());
    QVERIFY(controller.detectionGroups().isEmpty());
    sendGroupState(link, 0, CV_DETECTION_GROUP_CAR);
    QVERIFY(!controller.online());
    sendGroupState(link, 1, CV_DETECTION_GROUP_BOAT);
    sendResult(link, interrupted->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QCOMPARE(controller.detectionGroups(), QStringList({"BOAT"}));
    QVERIFY(!link.takeRequest());

    QVERIFY(controller.setDetectionGroups({"CAR"}));
    const auto old = link.takeRequest();
    QVERIFY(old);
    sendGroupState(link, 0, CV_DETECTION_GROUP_TRAIN, kRunId + 1);
    QVERIFY(!controller.waiting());
    QCOMPARE(controller.runId(), kRunId + 1);
    sendResult(link, old->request_id, CV_OPERATOR_STATUS_COMPLETED);
    sendGroupState(link, 2, CV_DETECTION_GROUP_CAR);
    QCOMPARE(controller.detectionGroups(), QStringList({"TRAIN"}));
    QVERIFY(!link.takeRequest());
    sendGroupState(link, 1, 0, kRunId + 1);
    QVERIFY(controller.detectionGroups().isEmpty());
    QVERIFY(!controller.setDetectionGroups({"CAR"}));
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

void CvOperatorControllerTest::_detectionGroupTimeout()
{
#ifdef MAVLINK_MSG_ID_CV_STATE
    SharedLinkConfigurationPtr config = std::make_shared<UDPConfiguration>(QStringLiteral("CV test"));
    TestLink link(config);
    QVERIFY(link.allocate());
    CvOperatorController controller;
    QSignalSpy errors(&controller, &CvOperatorController::detectionGroupsError);
    quint32 sequence = 0;
    QTimer heartbeat;
    connect(&heartbeat, &QTimer::timeout, this, [&] { sendGroupState(link, ++sequence, CV_DETECTION_GROUP_CAR); });
    heartbeat.start(400);
    sendGroupState(link, sequence, CV_DETECTION_GROUP_CAR);
    QVERIFY(controller.setDetectionGroups({"TRUCK", "SHIP"}));
    const auto first = link.takeRequest();
    QVERIFY(first);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.waiting(), 4000);
    const auto retry = link.takeRequest();
    QVERIFY(retry);
    QCOMPARE(retry->request_id, first->request_id);
    QCOMPARE(retry->run_id, first->run_id);
    QCOMPARE(retry->action, first->action);
    QCOMPARE(retry->detection_groups, first->detection_groups);
    QCOMPARE(errors.size(), 1);
    QVERIFY(controller.feedback().contains(QStringLiteral("outcome unknown")));
    QCOMPARE(controller.detectionGroups(), QStringList({"CAR"}));

    QVERIFY(controller.setDetectionGroups({"TRUCK", "SHIP"}));
    const auto next = link.takeRequest();
    QVERIFY(next && next->request_id != first->request_id);
    sendResult(link, first->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QVERIFY(controller.waiting());
    sendResult(link, next->request_id, CV_OPERATOR_STATUS_COMPLETED);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.waiting(), 4000);
    QVERIFY(!link.takeRequest());
    QCOMPARE(errors.size(), 2);
    QVERIFY(controller.feedback().contains(QStringLiteral("not confirmed")));
    QCOMPARE(controller.detectionGroups(), QStringList({"CAR"}));
#else
    QSKIP("CV operator messages are unavailable in this dialect");
#endif
}

UT_REGISTER_TEST(CvOperatorControllerTest, TestLabel::Unit)
