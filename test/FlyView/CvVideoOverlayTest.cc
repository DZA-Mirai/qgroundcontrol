#include "CvVideoOverlayTest.h"

#include <QtTest/QTest>
#include <algorithm>
#include <iterator>

#include "CvObservations.h"
#include "CvVideoOverlay.h"
#include "MAVLinkLib.h"
#include "MAVLinkProtocol.h"

using namespace std::chrono_literals;

namespace {
constexpr quint64 kRunId = 12345678901234567890ULL;
constexpr quint64 kFrameId = 4294967297ULL;

CvObservation observation(quint64 run, quint64 frame, QList<QRect> boxes = {QRect(400, 225, 192, 108)})
{
    return {{run, frame}, 0, {2720, 1530}, false, std::move(boxes)};
}

#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
mavlink_cv_observation_t wireObservation(quint64 frame)
{
    mavlink_cv_observation_t packet{};
    packet.run_id = kRunId;
    packet.frame_id = frame;
    packet.result_seq = 42;
    packet.source_width = 2720;
    packet.source_height = 1530;
    packet.box_count = 1;
    packet.boxes[0] = 400;
    packet.boxes[1] = 225;
    packet.boxes[2] = 592;
    packet.boxes[3] = 333;
    return packet;
}

mavlink_message_t encode(const mavlink_cv_observation_t& packet, uint8_t systemId = 42, uint8_t componentId = 191)
{
    mavlink_message_t message{};
    mavlink_msg_cv_observation_encode(systemId, componentId, &message, &packet);
    return message;
}
#endif
}  // namespace

void CvVideoOverlayTest::_historySelection()
{
    const CvObservationHistory::Clock::time_point start{};
    CvObservationHistory history;

    QVERIFY(history.insert(observation(kRunId, kFrameId + 2, {}), start));
    QVERIFY(history.insert(observation(kRunId - 1, kFrameId), start));
    QVERIFY(!history.select({kRunId, kFrameId}, start));
    QVERIFY(!history.select({kRunId + 1, kFrameId}, start));

    QVERIFY(history.insert(observation(kRunId, kFrameId), start + 10ms));
    const auto* exact = history.select({kRunId, kFrameId}, start + 10ms);
    QVERIFY(exact);
    QCOMPARE(exact->observation.key.runId, kRunId);
    QCOMPARE(exact->observation.key.frameId, kFrameId);
    QCOMPARE(exact->observation.boxes.size(), 1);
    QCOMPARE(history.select({kRunId, kFrameId + 1}, start + 10ms), exact);

    const auto* empty = history.select({kRunId, kFrameId + 2}, start + 10ms);
    QVERIFY(empty);
    QVERIFY(empty->observation.boxes.isEmpty());
    QCOMPARE(history.select({kRunId, kFrameId + 32}, start + 999ms), empty);
    QVERIFY(!history.select({kRunId, kFrameId + 33}, start + 999ms));
    QVERIFY(!history.insert(observation(kRunId, kFrameId + 2), start + 999ms));
    QVERIFY(!history.select({kRunId, kFrameId + 2}, start + 1s));
    QVERIFY(history.select({kRunId, kFrameId}, start + 1s));
}

void CvVideoOverlayTest::_historyCapacity()
{
    const CvObservationHistory::Clock::time_point now{};
    CvObservationHistory history;
    for (int i = 0; i <= CvObservationHistory::kCapacity; ++i) {
        QVERIFY(history.insert(observation(1, kFrameId + i), now));
    }
    QVERIFY(!history.select({1, kFrameId}, now));
    QVERIFY(history.select({1, kFrameId + 1}, now));
    QVERIFY(!history.insert(observation(1, kFrameId), now));

    QVERIFY(history.insert(observation(2, 0), now));
    QVERIFY(!history.select({1, kFrameId + 1}, now));
    QVERIFY(history.select({1, kFrameId + 2}, now));
    QVERIFY(history.select({2, 0}, now));
}

void CvVideoOverlayTest::_cropAndOrientation()
{
    const QVideoFrameFormat format(QSize(1920, 1080), QVideoFrameFormat::Format_NV12);
    const auto map = [&format](QRect box, QSize source) {
        return CvVideoOverlay::normalizedBox(box, source, format, QtVideo::Rotation::None, false);
    };
    QCOMPARE(map(QRect(400, 225, 192, 108), {2720, 1530}), QRectF(0, 0, 0.1, 0.1));
    QCOMPARE(map(QRect(350, 200, 146, 79), {2720, 1530}), QRectF(0, 0, 0.05, 0.05));
    QCOMPARE(map(QRect(1840, 1035, 600, 350), {2720, 1530}), QRectF(0.75, 0.75, 0.25, 0.25));
    QVERIFY(map(QRect(0, 0, 400, 225), {2720, 1530}).isEmpty());
    QVERIFY(map(QRect(1, 1, 2, 2), {1280, 720}).isEmpty());
    QCOMPARE(map(QRect(480, 540, 480, 270), {1920, 1080}), QRectF(0.25, 0.5, 0.25, 0.25));
    QCOMPARE(CvVideoOverlay::normalizedBox(QRect(480, 540, 480, 270), {1920, 1080}, format,
                                           QtVideo::Rotation::Clockwise90, true),
             QRectF(0.5, 0.25, 0.25, 0.25));
}

void CvVideoOverlayTest::_decodeObservation()
{
#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
    auto packet = wireObservation(kFrameId);
    const auto decoded = CvObservation::decode(encode(packet));
    QVERIFY(decoded);
    QCOMPARE(decoded->key.runId, kRunId);
    QCOMPARE(decoded->key.frameId, kFrameId);
    QCOMPARE(decoded->resultSeq, 42u);
    QCOMPARE(decoded->boxes, QList<QRect>{QRect(400, 225, 192, 108)});

    packet.mode = 2;
    QVERIFY(!CvObservation::decode(encode(packet)));
    packet.mode = 1;
    packet.box_count = 2;
    QVERIFY(!CvObservation::decode(encode(packet)));
    packet.box_count = 1;
    packet.boxes[2] = 2721;
    QVERIFY(!CvObservation::decode(encode(packet)));
    packet = wireObservation(kFrameId);
    packet.box_count = 0;
    QVERIFY(!CvObservation::decode(encode(packet)));
#else
    QSKIP("CV_OBSERVATION is unavailable in this dialect");
#endif
}

void CvVideoOverlayTest::_presentationUpdates()
{
#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
    QVideoSink sink;
    CvVideoOverlay overlay;
    overlay.setVideoSink(&sink);
    const QImage image(1920, 1080, QImage::Format_RGB32);
    const auto send = [](const mavlink_message_t& message) {
        emit MAVLinkProtocol::instance() -> messageReceived(nullptr, message);
    };

    const QVideoFrame first(image);
    QMetaObject::invokeMethod(
        &sink, [&] { VideoFramePresentation::deliver(&sink, first, {{kRunId, kFrameId}}); }, Qt::QueuedConnection);
    QTRY_VERIFY(sink.videoFrame() == first);
    QVERIFY(overlay.rectangles().isEmpty());
    QVERIFY(!VideoFramePresentation::identityFor(&sink, first));
    send(encode(wireObservation(kFrameId), 43));
    send(encode(wireObservation(kFrameId), 42, 192));
    send(encode(wireObservation(kFrameId + 1)));
    QVERIFY(overlay.rectangles().isEmpty());
    send(encode(wireObservation(kFrameId)));
    QCOMPARE(overlay.rectangles(), QVariantList{QRectF(0, 0, 0.1, 0.1)});

    auto empty = wireObservation(kFrameId + 2);
    empty.box_count = 0;
    for (int i = 0; i < 4; ++i) {
        empty.boxes[i] = 0;
    }
    send(encode(empty));
    QVERIFY(!overlay.rectangles().isEmpty());
    VideoFramePresentation::deliver(&sink, QVideoFrame(image), {{kRunId, kFrameId + 2}});
    QVERIFY(overlay.rectangles().isEmpty());

    auto tracking = wireObservation(kFrameId + 3);
    tracking.mode = 1;
    send(encode(tracking));
    const QVideoFrame trackedFrame(image);
    VideoFramePresentation::deliver(&sink, trackedFrame, {{kRunId, kFrameId + 3}});
    QVERIFY(overlay.tracking());
    QVERIFY(!overlay.rectangles().isEmpty());
    sink.setVideoFrame(QVideoFrame(image));
    QVERIFY(overlay.rectangles().isEmpty());
    VideoFramePresentation::deliver(&sink, trackedFrame, {{kRunId, kFrameId + 3}});
    QVERIFY(!overlay.rectangles().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(overlay.rectangles().isEmpty(), 2500);
#else
    QSKIP("CV_OBSERVATION is unavailable in this dialect");
#endif
}

void CvVideoOverlayTest::_searchHitPreservesObservation()
{
#ifdef MAVLINK_MSG_ID_CV_OBSERVATION
    QVideoSink sink;
    CvVideoOverlay overlay;
    overlay.setVideoSink(&sink);
    auto packet = wireObservation(kFrameId);
    packet.run_id = kRunId + 1;
    packet.box_count = 3;
    const uint16_t boxes[] = {0, 0, 10, 10, 350, 200, 496, 304, 450, 250, 500, 310};
    std::copy(std::begin(boxes), std::end(boxes), packet.boxes);
    emit MAVLinkProtocol::instance() -> messageReceived(nullptr, encode(packet));

    const QImage image(1920, 1080, QImage::Format_RGB32);
    VideoFramePresentation::deliver(&sink, QVideoFrame(image), {{packet.run_id, kFrameId + 7}});
    QCOMPARE(overlay.rectangles().size(), 2);
    const auto hit = overlay.hitTest(QPointF(0.01, 0.01));
    QVERIFY(hit);
    QCOMPARE(hit->identity.runId, packet.run_id);
    QCOMPARE(hit->identity.frameId, kFrameId);
    QCOMPARE(hit->boxIndex, 1);
    QCOMPARE(hit->sourceBox, QRect(350, 200, 146, 104));
    QVERIFY(overlay.hasSearchHit(QPointF(0.01, 0.01)));
    QVERIFY(!overlay.hasSearchHit(QPointF(0.035, 0.03)));
    QVERIFY(!overlay.hasSearchHit(QPointF(0.5, 0.5)));
#else
    QSKIP("CV_OBSERVATION is unavailable in this dialect");
#endif
}

UT_REGISTER_TEST(CvVideoOverlayTest, TestLabel::Unit)
