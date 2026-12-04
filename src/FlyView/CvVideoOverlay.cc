#include "CvVideoOverlay.h"

#include <algorithm>

#include "CvObservations.h"

namespace {
QRectF orient(QRectF rect, QtVideo::Rotation rotation, bool mirrored)
{
    switch (rotation) {
        case QtVideo::Rotation::None:
            break;
        case QtVideo::Rotation::Clockwise90:
            rect = {1 - rect.bottom(), rect.left(), rect.height(), rect.width()};
            break;
        case QtVideo::Rotation::Clockwise180:
            rect.moveTo(1 - rect.right(), 1 - rect.bottom());
            break;
        case QtVideo::Rotation::Clockwise270:
            rect = {rect.top(), 1 - rect.right(), rect.height(), rect.width()};
            break;
    }
    if (mirrored) {
        rect.moveLeft(1 - rect.right());
    }
    return rect;
}
}  // namespace

CvVideoOverlay::CvVideoOverlay(QObject* parent) : QObject(parent)
{
    _expiryTimer.setSingleShot(true);
    _expiryTimer.setTimerType(Qt::PreciseTimer);
    connect(&_expiryTimer, &QTimer::timeout, this, &CvVideoOverlay::_updateOverlay);
    connect(CvObservationReceiver::instance(), &CvObservationReceiver::observationReceived, this,
            &CvVideoOverlay::_updateOverlay);
}

void CvVideoOverlay::setVideoSink(QVideoSink* sink)
{
    if (_sink == sink) {
        return;
    }
    if (_sink) {
        disconnect(_sink, nullptr, this, nullptr);
    }
    _sink = sink;
    _frame.reset();
    if (_sink) {
        connect(sink, &QVideoSink::videoFrameChanged, this, [this, sink](const QVideoFrame& frame) {
            // A late notification from another producer or an old sink must not change this frame's overlay.
            if (_sink != sink || sink->videoFrame() != frame) {
                return;
            }
            _frame = VideoFramePresentation::identityFor(sink, frame);
            _format = frame.surfaceFormat();
            _rotation = frame.rotation();
            _mirrored = frame.mirrored();
            _updateOverlay();
        });
        connect(sink, &QObject::destroyed, this, [this] {
            _frame.reset();
            _updateOverlay();
            emit videoSinkChanged();
        });
    }
    _updateOverlay();
    emit videoSinkChanged();
}

QRectF CvVideoOverlay::normalizedBox(QRect box, QSize sourceSize, const QVideoFrameFormat& format,
                                     QtVideo::Rotation rotation, bool mirrored)
{
    const QSize videoSize = format.viewport().size();
    // Stage 4C's sender crops to the largest even dimensions inside 1920×1080, without resizing.
    const QSize expected(std::min(sourceSize.width(), 1920) & ~1, std::min(sourceSize.height(), 1080) & ~1);
    if (videoSize.isEmpty() || videoSize != expected) {
        return {};
    }
    const QPoint origin((sourceSize.width() - videoSize.width()) / 2, (sourceSize.height() - videoSize.height()) / 2);
    box = box.intersected(QRect(origin, videoSize));
    if (box.isEmpty()) {
        return {};
    }

    QRectF normalized(qreal(box.x() - origin.x()) / videoSize.width(), qreal(box.y() - origin.y()) / videoSize.height(),
                      qreal(box.width()) / videoSize.width(), qreal(box.height()) / videoSize.height());
    if (format.scanLineDirection() == QVideoFrameFormat::BottomToTop) {
        normalized.moveTop(1 - normalized.bottom());
    }
    normalized = orient(normalized, format.rotation(), format.isMirrored());
    return orient(normalized, rotation, mirrored);
}

void CvVideoOverlay::_updateOverlay()
{
    QVariantList rectangles;
    bool tracking = false;
    const auto now = CvObservationHistory::Clock::now();
    const auto* entry = _frame ? CvObservationReceiver::instance()->history().select(*_frame, now) : nullptr;
    if (entry) {
        const auto& observation = entry->observation;
        for (const QRect& box : observation.boxes) {
            const QRectF rect = normalizedBox(box, observation.sourceSize, _format, _rotation, _mirrored);
            if (!rect.isEmpty()) {
                rectangles.append(rect);
            }
        }
        tracking = observation.tracking;
    }

    if (!rectangles.isEmpty()) {
        // Also expire when video stops on the last frame and no more packets arrive.
        const auto remaining = entry->receivedAt + CvObservationHistory::kMaxAge - now;
        _expiryTimer.start(std::chrono::ceil<std::chrono::milliseconds>(remaining));
    } else {
        _expiryTimer.stop();
    }
    if (_rectangles != rectangles || _tracking != tracking) {
        _rectangles = std::move(rectangles);
        _tracking = tracking;
        emit overlayChanged();
    }
}
