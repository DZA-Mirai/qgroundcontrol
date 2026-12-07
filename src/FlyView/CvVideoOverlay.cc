#include "CvVideoOverlay.h"

#include "CvObservations.h"
#include "CvVideoGeometry.h"

CvVideoOverlay::CvVideoOverlay(QObject* parent) : QObject(parent)
{
    _expiryTimer.setSingleShot(true);
    _expiryTimer.setTimerType(Qt::PreciseTimer);
    connect(&_expiryTimer, &QTimer::timeout, this, &CvVideoOverlay::_updateOverlay);
    connect(CvObservationReceiver::instance(), &CvObservationReceiver::observationReceived, this,
            &CvVideoOverlay::_updateOverlay);
    connect(CvObservationReceiver::instance(), &CvObservationReceiver::searchZoneReceived, this,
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

void CvVideoOverlay::setOperatorController(CvOperatorController* controller)
{
    if (_operatorController == controller) {
        return;
    }
    if (_operatorController) {
        disconnect(_operatorController, nullptr, this, nullptr);
    }
    _operatorController = controller;
    if (_operatorController) {
        connect(controller, &CvOperatorController::stateChanged, this, &CvVideoOverlay::_updateOverlay);
    }
    _updateOverlay();
    emit operatorControllerChanged();
}

QRectF CvVideoOverlay::normalizedBox(QRect box, QSize sourceSize, const QVideoFrameFormat& format,
                                     QtVideo::Rotation rotation, bool mirrored)
{
    const QRect crop = CvVideoGeometry::sourceCrop(sourceSize, format.viewport().size());
    box = box.intersected(crop);
    if (box.isEmpty()) {
        return {};
    }

    const auto orientation = CvVideoGeometry::frameOrientation(format, rotation, mirrored);
    return CvVideoGeometry::toDisplay(crop, QRectF(0, 0, 1, 1), orientation).mapRect(QRectF(box));
}

std::optional<CvVideoOverlay::Hit> CvVideoOverlay::hitTest(QPointF normalizedPosition, bool* ambiguous) const
{
    std::optional<Hit> hit;
    for (qsizetype i = 0; i < _hits.size(); ++i) {
        if (_rectangles[i].toRectF().contains(normalizedPosition)) {
            if (hit) {
                if (ambiguous) {
                    *ambiguous = true;
                }
                return std::nullopt;
            }
            hit = _hits[i];
        }
    }
    return hit;
}

bool CvVideoOverlay::hasSearchHit(QPointF normalizedPosition) const
{
    return !_tracking && hitTest(normalizedPosition).has_value();
}

bool CvVideoOverlay::prepareSearchHit(QPointF normalizedPosition) const
{
    if (!_operatorController || _tracking) {
        return false;
    }
    bool ambiguous = false;
    const auto hit = hitTest(normalizedPosition, &ambiguous);
    if (ambiguous) {
        _operatorController->prepareAmbiguousSelection();
        return true;
    }
    return hit && _operatorController->prepareSelection(hit->identity, hit->boxIndex, hit->sourceBox, _expires);
}

void CvVideoOverlay::_updateOverlay()
{
    QVariantList rectangles;
    _hits.clear();
    bool tracking = false;
    QRectF searchZone;
    const auto now = CvObservationHistory::Clock::now();
    const auto* receiver = CvObservationReceiver::instance();
    const auto* entry = _frame ? receiver->history().select(*_frame, now) : nullptr;
    if (entry && (!_operatorController || _operatorController->allowsObservation(entry->observation.key.runId,
                                                                                entry->observation.tracking))) {
        const auto& observation = entry->observation;
        for (qsizetype index = 0; index < observation.boxes.size(); ++index) {
            const QRect& box = observation.boxes[index];
            const QRectF rect = normalizedBox(box, observation.sourceSize, _format, _rotation, _mirrored);
            if (!rect.isEmpty()) {
                rectangles.append(rect);
                _hits.append(Hit{observation.key, index, box});
            }
        }
        tracking = observation.tracking;
    }

    auto expiry = CvObservationHistory::Clock::time_point::max();
    if (!rectangles.isEmpty()) {
        // Also expire when video stops on the last frame and no more packets arrive.
        _expires = entry->receivedAt + CvObservationHistory::kMaxAge;
        expiry = _expires;
    }
    const auto& zone = receiver->searchZone();
    // Zone geometry is fixed within a run. Frame ID orders updates independently of video latency.
    if (_frame && _operatorController && zone && _frame->runId == zone->key.runId &&
        _operatorController->allowsObservation(zone->key.runId, false) &&
        now - zone->receivedAt < CvSearchZone::kMaxAge) {
        searchZone = normalizedBox(zone->box, zone->sourceSize, _format, _rotation, _mirrored);
        if (!searchZone.isEmpty()) {
            expiry = std::min(expiry, zone->receivedAt + CvSearchZone::kMaxAge);
        }
    }
    if (expiry == CvObservationHistory::Clock::time_point::max()) {
        _expiryTimer.stop();
    } else {
        _expiryTimer.start(std::chrono::ceil<std::chrono::milliseconds>(expiry - now));
    }
    if (_rectangles != rectangles || _tracking != tracking || _searchZone != searchZone) {
        _rectangles = std::move(rectangles);
        _tracking = tracking;
        _searchZone = searchZone;
        emit overlayChanged();
    }
}
