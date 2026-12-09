#include "CvManualEditorTest.h"

#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include "CvManualEditor.h"
#include "MultiVehicleManager.h"

namespace {
constexpr VideoFrameIdentity kIdentity{12345678901234567890ULL, 9007199254740993ULL};

QVideoFrame makeFrame(QColor color, QtVideo::Rotation rotation = QtVideo::Rotation::None, bool mirrored = false)
{
    QImage image(80, 40, QImage::Format_RGB32);
    image.fill(color);
    QVideoFrame frame(image);
    frame.setRotation(rotation);
    frame.setMirrored(mirrored);
    return frame;
}

QByteArray firstPixel(QVideoFrame frame)
{
    if (!frame.map(QVideoFrame::ReadOnly)) {
        return {};
    }
    const QByteArray value = frame.mappedBytes(0) >= static_cast<int>(sizeof(QRgb))
                                 ? QByteArray(reinterpret_cast<const char*>(frame.bits(0)), sizeof(QRgb))
                                 : QByteArray();
    frame.unmap();
    return value;
}

struct Player
{
    QQuickWindow window;
    QVideoSink live;
    QVideoSink snapshot;
    CvManualEditor editor;

    Player()
    {
        editor.setVideoWindow(&window);
        editor.setLiveSink(&live);
        editor.setFrozenSink(&snapshot);
        editor.setViewport(QRectF(0, 0, 80, 80));
        editor.setContentRect(QRectF(0, 20, 80, 40));
    }

    void deliver(const QVideoFrame& frame, VideoFrameIdentity identity = kIdentity)
    {
        VideoFramePresentation::deliver(&live, frame, identity);
    }

    void draw(QPointF start, QPointF end)
    {
        if (editor.beginDrag(start, 4)) {
            editor.drag(end);
            editor.endDrag();
        }
    }
};
}  // namespace

void CvManualEditorTest::_freezeSynchronizedFrame()
{
    Player player;
    const auto red = makeFrame(Qt::red);
    const auto blue = makeFrame(Qt::blue);
    player.deliver(red);
    QVERIFY(!player.editor.freeze());
    emit player.window.afterSynchronizing();
    player.deliver(makeFrame(Qt::green), {kIdentity.runId, kIdentity.frameId + 1});
    QVERIFY(player.editor.freeze());
    QVERIFY(player.editor.frozenIdentity());
    QCOMPARE(player.editor.frozenIdentity()->runId, kIdentity.runId);
    QCOMPARE(player.editor.frozenIdentity()->frameId, kIdentity.frameId);
    QVERIFY(!firstPixel(red).isEmpty());
    QVERIFY(firstPixel(red) != firstPixel(blue));
    QCOMPARE(firstPixel(player.snapshot.videoFrame()), firstPixel(red));

    player.deliver(blue, {kIdentity.runId, kIdentity.frameId + 2});
    emit player.window.afterSynchronizing();
    QCOMPARE(firstPixel(player.live.videoFrame()), firstPixel(blue));
    QCOMPARE(firstPixel(player.snapshot.videoFrame()), firstPixel(red));
    player.editor.release();
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QVERIFY(!player.editor.frozenIdentity());
    QVERIFY(player.editor.freeze());
    QCOMPARE(firstPixel(player.snapshot.videoFrame()), firstPixel(blue));
}

void CvManualEditorTest::_releaseOnSourceChange()
{
    Player player;
    player.deliver(makeFrame(Qt::red));
    emit player.window.afterSynchronizing();
    QVERIFY(player.editor.freeze());
    player.deliver(makeFrame(Qt::green), {kIdentity.runId + 1, 1});
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QVERIFY(!player.editor.freeze());

    emit player.window.afterSynchronizing();
    QVERIFY(player.editor.freeze());
    player.live.setVideoFrame({});
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.editor.freeze());
    player.deliver(makeFrame(Qt::blue));
    emit player.window.afterSynchronizing();
    QVERIFY(player.editor.freeze());
    player.editor.setLiveSink(nullptr);
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.editor.freeze());
}

void CvManualEditorTest::_releaseOnDestruction()
{
    QQuickWindow window;
    QVideoSink live;
    QVideoSink snapshot;
    const auto frame = makeFrame(Qt::red);
    {
        CvManualEditor editor;
        editor.setVideoWindow(&window);
        editor.setLiveSink(&live);
        editor.setFrozenSink(&snapshot);
        editor.setViewport(QRectF(0, 0, 80, 80));
        editor.setContentRect(QRectF(0, 20, 80, 40));
        VideoFramePresentation::deliver(&live, frame, kIdentity);
        emit window.afterSynchronizing();
        QVERIFY(editor.freeze());
        QVERIFY(snapshot.videoFrame().isValid());
    }
    QVERIFY(!snapshot.videoFrame().isValid());
    QCOMPARE(live.videoFrame(), frame);
}

void CvManualEditorTest::_editInVisibleVideo()
{
    Player player;
    player.deliver(makeFrame(Qt::red));
    emit player.window.afterSynchronizing();
    QVERIFY(!player.editor.beginDrag(QPointF(20, 10), 4));
    QVERIFY(!player.editor.frozen());
    player.draw(QPointF(16, 30), QPointF(48, 50));
    QCOMPARE(player.editor.sourceBox(), QRectF(16, 10, 32, 20));
    QVERIFY(player.editor.canConfirm());

    QVERIFY(player.editor.beginDrag(QPointF(48, 50), 4));
    player.editor.drag(QPointF(72, 55));
    player.editor.cancelDrag();
    QCOMPARE(player.editor.displayBox(), QRectF(16, 30, 32, 20));
    player.draw(QPointF(48, 50), QPointF(64, 55));
    QCOMPARE(player.editor.sourceBox(), QRectF(16, 10, 48, 25));
    player.draw(QPointF(40, 40), QPointF(90, 79));
    QCOMPARE(player.editor.sourceBox(), QRectF(32, 15, 48, 25));

    QVERIFY(player.editor.beginDrag(QPointF(40, 43), 4));
    player.editor.drag(QPointF(20, 28));
    player.editor.setContentRect(QRectF(0, 0, 160, 80));
    QCOMPARE(player.editor.sourceBox(), QRectF(32, 15, 48, 25));
    QCOMPARE(player.editor.visibleVideo(), QRectF(0, 0, 80, 80));
    QVERIFY(!player.editor.canConfirm());
    player.draw(QPointF(16, 10), QPointF(130, 60));
    QCOMPARE(player.editor.sourceBox(), QRectF(8, 5, 32, 25));
    QVERIFY(player.editor.canConfirm());
    player.editor.release();

    player.deliver(makeFrame(Qt::blue, QtVideo::Rotation::Clockwise90, true));
    emit player.window.afterSynchronizing();
    player.editor.setContentRect(QRectF(20, 0, 40, 80));
    QVERIFY(player.editor.freeze());
    QCOMPARE(player.snapshot.videoFrame().rotation(), QtVideo::Rotation::Clockwise90);
    QVERIFY(player.snapshot.videoFrame().mirrored());
    player.draw(QPointF(28, 16), QPointF(48, 48));
    QCOMPARE(player.editor.sourceBox(), QRectF(16, 8, 32, 20));
}

void CvManualEditorTest::_mouseAndTouch()
{
    Player player;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl.FlyView
        CvRegionEditor { drawingEnabled: false }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> view(
        component.createWithInitialProperties({{QStringLiteral("editor"), QVariant::fromValue(&player.editor)}}));
    auto* item = qobject_cast<QQuickItem*>(view.data());
    QVERIFY2(item, qPrintable(component.errorString()));
    item->setParentItem(player.window.contentItem());
    player.window.resize(80, 80);
    player.window.show();
    QTRY_VERIFY(player.window.isExposed());
    player.deliver(makeFrame(Qt::red));
    emit player.window.afterSynchronizing();

    QTest::mouseClick(&player.window, Qt::LeftButton, Qt::NoModifier, QPoint(8, 25));
    QVERIFY(!player.editor.frozen());
    QVERIFY(view->setProperty("drawingEnabled", true));
    QTest::mouseClick(&player.window, Qt::LeftButton, Qt::NoModifier, QPoint(8, 15));
    QVERIFY(!player.editor.frozen());
    QTest::mousePress(&player.window, Qt::LeftButton, Qt::NoModifier, QPoint(8, 25));
    QVERIFY(player.editor.frozen());
    QVERIFY(player.editor.remainingMs() > 0);
    QTest::mouseMove(&player.window, QPoint(36, 44));
    QTest::mouseRelease(&player.window, Qt::LeftButton, Qt::NoModifier, QPoint(36, 44));
    QCOMPARE(player.editor.displayBox(), QRectF(8, 25, 28, 19));
    player.editor.release();

    auto* touch = QTest::createTouchDevice();
    QTest::touchEvent(&player.window, touch).press(0, QPoint(76, 34), &player.window);
    QTRY_VERIFY(player.editor.frozen());
    QTest::touchEvent(&player.window, touch).move(0, QPoint(72, 54), &player.window);
    QTest::touchEvent(&player.window, touch).release(0, QPoint(60, 54), &player.window);
    QTRY_COMPARE(player.editor.displayBox(), QRectF(60, 34, 16, 20));
    QVERIFY(player.editor.canConfirm());
}

void CvManualEditorTest::_firstGestureWithVideoOutput()
{
    QQuickWindow window;
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl.FlyView
        FlightDisplayViewVideoOutput {
            width: 80
            height: 80
            showCvOverlay: true
            cvDrawingEnabled: true
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QScopedPointer<QQuickItem> output(qobject_cast<QQuickItem*>(component.create()));
    QVERIFY2(output, qPrintable(component.errorString()));
    auto* const editor = output->property("cvEditor").value<CvManualEditor*>();
    auto* const sink = output->property("videoSink").value<QVideoSink*>();
    auto* const frozenOutput = output->findChild<QQuickItem*>(QStringLiteral("cvFrozenVideo"));
    QVERIFY(editor);
    QVERIFY(sink);
    QVERIFY(frozenOutput);
    output->setParentItem(window.contentItem());
    window.resize(80, 80);
    window.show();
    QTRY_VERIFY(window.isExposed());
    // The fixture attaches the QML item to a window created outside QML.
    editor->setVideoWindow(&window);
    QCOMPARE(editor->liveSink(), sink);
    QVERIFY(editor->frozenSink());

    VideoFramePresentation::deliver(sink, makeFrame(Qt::red), kIdentity);
    QTRY_COMPARE(editor->visibleVideo(), QRectF(0, 20, 80, 40));
    emit window.afterSynchronizing();
    QVERIFY(!editor->frozen());
    QVERIFY(editor->beginDrag(QPointF(8, 25), 4));
    QVERIFY(editor->frozen());
    QTRY_COMPARE(frozenOutput->property("contentRect").toRectF(), QRectF(0, 20, 80, 40));
    editor->drag(QPointF(36, 44));
    editor->endDrag();
    QCOMPARE(editor->displayBox(), QRectF(8, 25, 28, 19));
    QVERIFY(editor->canConfirm());
}

void CvManualEditorTest::_demoPhases()
{
    Player player;
    QVERIFY(!MultiVehicleManager::instance()->activeVehicle());
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral("qrc:/qml"));
    QQmlComponent component(&engine);
    component.setData(R"(
        import QGroundControl.FlyView
        CvOperatorDemo {
            primary: true
            decoding: true
            readonly property int search: CvOperatorDemo.Search
            readonly property int track: CvOperatorDemo.Track
            readonly property int manual: CvOperatorDemo.Manual
            readonly property int draw: CvOperatorDemo.Draw
            readonly property int refine: CvOperatorDemo.Refine
            readonly property int catchup: CvOperatorDemo.Catchup
            readonly property int waiting: CvOperatorDemo.Waiting
            readonly property int unavailable: CvOperatorDemo.Unavailable
        }
    )",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> demo(
        component.createWithInitialProperties({{QStringLiteral("editor"), QVariant::fromValue(&player.editor)}}));
    QVERIFY2(demo, qPrintable(component.errorString()));
    const auto isPhase = [&demo](const char* phase) { return demo->property("phase") == demo->property(phase); };
    const auto showsObservations = [&demo] { return demo->property("observationsVisible").toBool(); };
    auto* const search = demo->findChild<QObject*>(QStringLiteral("cvSearchMode"));
    auto* const manual = demo->findChild<QObject*>(QStringLiteral("cvManualRegion"));
    auto* const cancel = demo->findChild<QObject*>(QStringLiteral("cvCancelRegion"));
    const auto* mode = demo->findChild<QObject*>(QStringLiteral("cvOperatorMode"));
    QVERIFY(search);
    QVERIFY(manual);
    QVERIFY(cancel);
    QVERIFY(mode);

    player.deliver(makeFrame(Qt::red));
    emit player.window.afterSynchronizing();
    QVERIFY(isPhase("search"));
    QCOMPARE(mode->property("text").toString(), QStringLiteral("CV demo · Search"));
    QVERIFY(showsObservations());
    QVERIFY(QMetaObject::invokeMethod(manual, "clicked"));
    QVERIFY(isPhase("manual"));
    QVERIFY(!showsObservations());
    QVERIFY(demo->property("drawingEnabled").toBool());
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QCOMPARE(player.editor.remainingMs(), 0);
    const auto blue = makeFrame(Qt::blue);
    player.deliver(blue, {kIdentity.runId, kIdentity.frameId + 1});
    emit player.window.afterSynchronizing();
    QCOMPARE(player.live.videoFrame(), blue);
    QVERIFY(isPhase("manual"));
    QVERIFY(QMetaObject::invokeMethod(demo.data(), "confirmDraw"));
    QVERIFY(isPhase("manual"));

    player.draw(QPointF(8, 25), QPointF(40, 45));
    QVERIFY(isPhase("draw"));
    QVERIFY(!showsObservations());
    QVERIFY(player.editor.remainingMs() > 0);
    QCOMPARE(firstPixel(player.snapshot.videoFrame()), firstPixel(blue));
    const QRectF box = player.editor.displayBox();
    QVERIFY(!box.isEmpty());
    QVERIFY(QMetaObject::invokeMethod(demo.data(), "confirmDraw"));
    QVERIFY(isPhase("refine"));
    QVERIFY(!player.editor.frozen());
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QVERIFY(!player.editor.frozenIdentity());
    QCOMPARE(player.editor.remainingMs(), 0);
    QCOMPARE(player.editor.displayBox(), box);
    QVERIFY(!showsObservations());
    QVERIFY(!demo->property("drawingEnabled").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(isPhase("catchup"), 1500);
    QCOMPARE(player.editor.displayBox(), box);
    QVERIFY(!showsObservations());
    QTRY_VERIFY_WITH_TIMEOUT(isPhase("track"), 1800);
    QVERIFY(!showsObservations());
    QVERIFY(player.editor.displayBox().isEmpty());

    QVERIFY(demo->setProperty("decoding", false));
    QVERIFY(isPhase("unavailable"));
    QVERIFY(!showsObservations());
    QVERIFY(demo->setProperty("decoding", true));
    QVERIFY(isPhase("search"));
    QVERIFY(showsObservations());
    QVERIFY(QMetaObject::invokeMethod(demo.data(), "selectSearchBox"));
    QVERIFY(isPhase("waiting"));
    QVERIFY(!showsObservations());
    QTRY_VERIFY_WITH_TIMEOUT(isPhase("track"), 1500);
    QVERIFY(!showsObservations());
    QVERIFY(QMetaObject::invokeMethod(search, "clicked"));
    QVERIFY(isPhase("search"));
    QVERIFY(showsObservations());

    QVERIFY(QMetaObject::invokeMethod(manual, "clicked"));
    QVERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
    QVERIFY(isPhase("search"));
    QVERIFY(showsObservations());
    QVERIFY(!player.editor.frozen());

    QVERIFY(QMetaObject::invokeMethod(manual, "clicked"));
    player.draw(QPointF(8, 25), QPointF(40, 45));
    QVERIFY(player.editor.frozen());
    QVERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
    QVERIFY(isPhase("search"));
    QVERIFY(showsObservations());
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QVERIFY(player.editor.displayBox().isEmpty());

    QVERIFY(QMetaObject::invokeMethod(manual, "clicked"));
    player.draw(QPointF(8, 25), QPointF(40, 45));
    QVERIFY(player.editor.frozen());
    QVERIFY(demo->setProperty("primary", false));
    QVERIFY(isPhase("search"));
    QVERIFY(!player.snapshot.videoFrame().isValid());

    QVERIFY(demo->setProperty("primary", true));
    QVERIFY(QMetaObject::invokeMethod(manual, "clicked"));
    player.draw(QPointF(8, 25), QPointF(40, 45));
    QSignalSpy timedOut(&player.editor, &CvManualEditor::timedOut);
    QTRY_COMPARE_WITH_TIMEOUT(timedOut.count(), 1, 3600);
    QVERIFY(!player.snapshot.videoFrame().isValid());
    QVERIFY(player.editor.displayBox().isEmpty());
    QVERIFY(isPhase("search"));
    QVERIFY(showsObservations());
    QVERIFY(demo->property("drawExpired").toBool());
}

UT_REGISTER_TEST(CvManualEditorTest, TestLabel::Unit)
