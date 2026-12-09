#include "CvManualEditor.h"

#include <QtCore/QLineF>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "CvVideoGeometry.h"

namespace {
int duration(const char* name, int fallback, int minimum, int maximum)
{
    bool ok = false;
    const int value = qEnvironmentVariableIntValue(name, &ok);
    return ok && value >= minimum && value <= maximum ? value : fallback;
}

QVideoFrame copyCpuFrame(QVideoFrame source)
{
    if (!source.isValid() || source.handleType() != QVideoFrame::NoHandle || !source.map(QVideoFrame::ReadOnly)) {
        return {};
    }
    QVideoFrame copy(source.surfaceFormat());
    const bool writable = copy.map(QVideoFrame::WriteOnly);
    bool valid = writable && source.planeCount() == copy.planeCount() && copy.planeCount() > 0;
    for (int plane = 0; valid && plane < source.planeCount(); ++plane) {
        const int fromStride = source.bytesPerLine(plane);
        const int toStride = copy.bytesPerLine(plane);
        if (fromStride <= 0 || toStride <= 0) {
            valid = false;
            break;
        }
        const int rows = copy.mappedBytes(plane) / toStride;
        if (rows <= 0 || rows > source.mappedBytes(plane) / fromStride) {
            valid = false;
            break;
        }
        // The Qt allocation can have different row alignment from the decoder.
        std::memset(copy.bits(plane), 0, copy.mappedBytes(plane));
        for (int row = 0; row < rows; ++row) {
            std::memcpy(copy.bits(plane) + row * toStride, source.bits(plane) + row * fromStride,
                        std::min(fromStride, toStride));
        }
    }
    if (writable) {
        copy.unmap();
    }
    source.unmap();
    if (!valid) {
        return {};
    }
    copy.setRotation(source.rotation());
    copy.setMirrored(source.mirrored());
    copy.setStartTime(source.startTime());
    copy.setEndTime(source.endTime());
    return copy;
}

QPointF clampPoint(QPointF p, const QRectF& rect)
{
    return {std::clamp(p.x(), rect.left(), rect.right()), std::clamp(p.y(), rect.top(), rect.bottom())};
}
}  // namespace

CvManualEditor::CvManualEditor(QObject* parent) : QObject(parent)
{
    _timer.setInterval(50);
    _timer.setTimerType(Qt::PreciseTimer);
    connect(&_timer, &QTimer::timeout, this, [this] {
        if (_deadline.hasExpired()) {
            release();
            emit timedOut();
        } else {
            emit remainingChanged();
        }
    });
    _refineTimer.setSingleShot(true);
    _refineTimer.setTimerType(Qt::PreciseTimer);
    connect(&_refineTimer, &QTimer::timeout, this, &CvManualEditor::_confirmRefine);
}

CvManualEditor::~CvManualEditor()
{
    if (frozen() && _frozenSink) {
        _timer.stop();
        _frozenSink->setVideoFrame({});
    }
}

bool CvManualEditor::demoEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("QGC_CV_OPERATOR_DEMO") == 1;
    return enabled;
}

int CvManualEditor::refineDuration() const
{
    return duration("QGC_CV_REFINE_MS", 750, 500, 1000);
}

void CvManualEditor::setController(CvOperatorController* controller)
{
    if (_controller == controller) {
        return;
    }
    if (_controller) {
        disconnect(_controller, nullptr, this, nullptr);
    }
    release();
    _controller = controller;
    if (_controller) {
        connect(controller, &CvOperatorController::stateChanged, this, &CvManualEditor::_stateChanged);
        connect(controller, &CvOperatorController::requestChanged, this, &CvManualEditor::draftChanged);
        connect(controller, &CvOperatorController::requestFinished, this, [this](bool completed) {
            if (!completed && frozen() && !_drawConfirmed) {
                release();
            }
        });
    }
    emit controllerChanged();
}

void CvManualEditor::_stateChanged()
{
    if (!_editedOperation) {
        return;
    }
    if (!_controller->remoteControlAllowed() || !_drawIdentity || _controller->runId() != _drawIdentity->runId ||
        _controller->operationId() != _editedOperation) {
        release();
        return;
    }
    switch (_controller->mode()) {
        case CvOperatorController::Manual:
            break;
        case CvOperatorController::Draw:
            _drawConfirmed = true;
            _deadline = QDeadlineTimer(_controller->drawRemainingMs(), Qt::PreciseTimer);
            emit remainingChanged();
            emit draftChanged();
            break;
        case CvOperatorController::Refine:
            resumeVideo();
            break;
        case CvOperatorController::Catchup:
            endRefine();
            break;
        default:
            release();
            break;
    }
}

void CvManualEditor::setLiveSink(QVideoSink* sink)
{
    if (sink == _liveSink) {
        return;
    }
    if (_liveSink) {
        disconnect(_liveSink, nullptr, this, nullptr);
    }
    invalidate();
    _liveSink = sink;
    if (sink) {
        connect(sink, &QObject::destroyed, this, [this] {
            invalidate();
            emit liveSinkChanged();
        });
        connect(sink, &QVideoSink::videoFrameChanged, this, [this, sink](const QVideoFrame& frame) {
            if (_liveSink != sink || sink->videoFrame() != frame) {
                return;
            }
            if (!frame.isValid()) {
                invalidate();
                return;
            }
            const auto identity = VideoFramePresentation::identityFor(sink, frame);
            const auto draftIdentity = _drawIdentity ? _drawIdentity : _frozenIdentity;
            if (draftIdentity && identity && identity->runId != draftIdentity->runId) {
                invalidate();
            }
            _live = {frame, identity};
        });
    }
    emit liveSinkChanged();
}

void CvManualEditor::setFrozenSink(QVideoSink* sink)
{
    if (sink == _frozenSink) {
        return;
    }
    release();
    if (_frozenSink) {
        disconnect(_frozenSink, nullptr, this, nullptr);
    }
    _frozenSink = sink;
    if (sink) {
        connect(sink, &QObject::destroyed, this, [this] {
            release();
            emit frozenSinkChanged();
        });
    }
    emit frozenSinkChanged();
}

void CvManualEditor::setVideoWindow(QQuickWindow* window)
{
    if (window == _window) {
        return;
    }
    if (_window) {
        disconnect(_window, nullptr, this, nullptr);
    }
    invalidate();
    _window = window;
    if (window) {
        connect(window, &QObject::destroyed, this, [this] {
            invalidate();
            emit videoWindowChanged();
        });
        connect(
            window, &QQuickWindow::afterSynchronizing, this,
            [this] {
                // Qt Quick blocks the GUI thread during synchronization. Sample the
                // same GUI delivery that VideoOutput has just consumed.
                QMutexLocker lock(&_frameMutex);
                _synchronized = _live;
            },
            Qt::DirectConnection);
    }
    emit videoWindowChanged();
}

bool CvManualEditor::freeze()
{
    if (!_crop.isEmpty() || !_frozenSink || visibleVideo().isEmpty()) {
        return false;
    }
    const Frame current = _presented();
    if (!current.pixels.isValid()) {
        return false;
    }

    const auto format = current.pixels.surfaceFormat();
    const QSize video = format.viewport().size();
    QRect crop;
    if (_controller) {
        if (!current.identity || current.identity->runId != _controller->runId() ||
            _controller->mode() != CvOperatorController::Manual || _controller->waiting()) {
            return false;
        }
        crop = CvVideoGeometry::sourceCrop(_controller->sourceSize(), video);
    } else {
        const auto demoSize = qEnvironmentVariable("QGC_CV_DEMO_SOURCE_SIZE").split(u'x');
        bool widthOk = false;
        bool heightOk = false;
        const int width = demoSize.value(0).toInt(&widthOk);
        const int height = demoSize.value(1).toInt(&heightOk);
        crop = widthOk && heightOk && demoSize.size() == 2 ? CvVideoGeometry::sourceCrop(QSize(width, height), video)
                                                           : QRect(QPoint(), video);
    }
    if (crop.isEmpty()) {
        return false;
    }
    const auto copied = copyCpuFrame(current.pixels);
    if (!copied.isValid()) {
        return false;
    }
    _frozenSink->setVideoFrame(copied);
    _crop = crop;
    _orientation = CvVideoGeometry::frameOrientation(format, current.pixels.rotation(), current.pixels.mirrored());
    _frozenIdentity = current.identity;
    _deadline = QDeadlineTimer(
        _controller ? CvOperatorController::kRequestTimeoutMs : duration("QGC_CV_DRAW_MS", 10000, 100, 120000),
        Qt::PreciseTimer);
    if (_controller) {
        _editedOperation = _controller->operationId();
        _drawIdentity = current.identity;
    }
    _timer.start();
    emit frozenChanged();
    emit remainingChanged();
    if (_controller && !_controller->beginDraw(*current.identity)) {
        release();
        return false;
    }
    return true;
}

CvManualEditor::Frame CvManualEditor::_presented() const
{
    QMutexLocker lock(&_frameMutex);
    return _synchronized;
}

void CvManualEditor::resumeVideo()
{
    if (!frozen()) {
        return;
    }
    // REFINE keeps the source rectangle while the CPU snapshot is released.
    _timer.stop();
    _frozenIdentity.reset();
    if (_frozenSink) {
        _frozenSink->setVideoFrame({});
    }
    emit draftChanged();
    emit frozenChanged();
    emit remainingChanged();
}

void CvManualEditor::release()
{
    if (_crop.isEmpty()) {
        return;
    }
    _crop = {};
    _box = {};
    _originalBox = {};
    _drag = Drag::None;
    _editedOperation = 0;
    _drawIdentity.reset();
    _drawConfirmed = false;
    endRefine();
    if (frozen()) {
        resumeVideo();
    } else {
        emit draftChanged();
    }
}

void CvManualEditor::invalidate()
{
    _live = {};
    {
        QMutexLocker lock(&_frameMutex);
        _synchronized = {};
    }
    release();
}

int CvManualEditor::remainingMs() const
{
    return frozen() ? static_cast<int>(_deadline.remainingTime()) : 0;
}

void CvManualEditor::setContentRect(const QRectF& rect)
{
    if (rect != _content) {
        _content = rect;
        _geometryChanged();
    }
}

void CvManualEditor::setViewport(const QRectF& rect)
{
    if (rect != _viewport) {
        _viewport = rect;
        _geometryChanged();
    }
}

void CvManualEditor::_geometryChanged()
{
    cancelDrag();
    endRefine();
    emit geometryChanged();
    emit draftChanged();
}

QTransform CvManualEditor::_displayTransform() const
{
    return CvVideoGeometry::toDisplay(_crop, _content, _orientation);
}

QRectF CvManualEditor::_visibleSource() const
{
    return _displayTransform().inverted().mapRect(visibleVideo()).intersected(_crop);
}

QRectF CvManualEditor::displayBox() const
{
    return !_crop.isEmpty() && !_content.isEmpty() ? _displayTransform().mapRect(_box) : QRectF();
}

bool CvManualEditor::canConfirm() const
{
    return (!_controller ||
            (_drawConfirmed && _controller->mode() == CvOperatorController::Draw && !_controller->waiting())) &&
           frozen() && !_deadline.hasExpired() && !_content.isEmpty() && _drag == Drag::None && _box.width() >= 4 &&
           _box.height() >= 4 && _visibleSource().adjusted(-1e-6, -1e-6, 1e-6, 1e-6).contains(_box);
}

bool CvManualEditor::beginDrag(QPointF position, qreal handleRadius)
{
    if (_controller && _controller->waiting()) {
        return false;
    }
    if (!visibleVideo().contains(position) || (!frozen() && !freeze()) || _deadline.hasExpired()) {
        return false;
    }
    const QTransform transform = _displayTransform();
    _dragAnchor = transform.inverted().map(position);
    _originalBox = _box;
    _drag = Drag::Draw;
    if (!_box.isEmpty()) {
        const std::array corners{_box.topLeft(), _box.topRight(), _box.bottomRight(), _box.bottomLeft()};
        qreal closest = handleRadius;
        for (size_t i = 0; i < corners.size(); ++i) {
            const QPointF corner = transform.map(corners[i]);
            const qreal distance = QLineF(position, corner).length();
            if (visibleVideo().contains(corner) && distance <= closest) {
                _drag = Drag::Resize;
                _oppositeCorner = corners[(i + 2) % corners.size()];
                closest = distance;
            }
        }
        if (_drag == Drag::Draw && _box.contains(_dragAnchor)) {
            _drag = Drag::Move;
        }
    }
    if (_drag == Drag::Draw) {
        _box = QRectF(_dragAnchor, QSizeF(0, 0));
    }
    emit draftChanged();
    return true;
}

void CvManualEditor::drag(QPointF position)
{
    if (_drag == Drag::None || _deadline.hasExpired()) {
        return;
    }
    const QRectF bounds = _visibleSource();
    const QPointF point = clampPoint(_displayTransform().inverted().map(position), bounds);
    if (_drag == Drag::Move) {
        _box = _originalBox.intersected(bounds);
        const QRectF limits(bounds.topLeft(), bounds.bottomRight() - QPointF(_box.width(), _box.height()));
        _box.moveTopLeft(clampPoint(_box.topLeft() + point - _dragAnchor, limits));
    } else {
        const QPointF anchor = _drag == Drag::Draw ? _dragAnchor : clampPoint(_oppositeCorner, bounds);
        _box = QRectF(anchor, point).normalized();
    }
    emit draftChanged();
}

void CvManualEditor::endDrag()
{
    _drag = Drag::None;
    emit draftChanged();
}

void CvManualEditor::cancelDrag()
{
    if (_drag != Drag::None) {
        _box = _originalBox;
        endDrag();
    }
}

bool CvManualEditor::submitDraw()
{
    if (!_controller || !canConfirm()) {
        return false;
    }
    const int left = std::floor(_box.left()), top = std::floor(_box.top());
    const QRect box(left, top, std::ceil(_box.right()) - left, std::ceil(_box.bottom()) - top);
    if (!_controller->saveTemplate(box)) {
        return false;
    }
    _box = QRectF(box);
    emit draftChanged();
    return true;
}

bool CvManualEditor::beginRefine(QPointF position)
{
    if (!_controller || _controller->waiting() || _controller->mode() != CvOperatorController::Refine ||
        !_drawIdentity || _box.isEmpty() || !visibleVideo().contains(position)) {
        return false;
    }
    const auto current = _presented();
    if (!current.identity || current.identity->runId != _drawIdentity->runId ||
        current.identity->frameId <= _drawIdentity->frameId) {
        return false;
    }
    const auto format = current.pixels.surfaceFormat();
    _orientation = CvVideoGeometry::frameOrientation(format, current.pixels.rotation(), current.pixels.mirrored());
    const auto display = displayBox();
    const qreal dx = std::max({display.left() - position.x(), 0.0, position.x() - display.right()});
    const qreal dy = std::max({display.top() - position.y(), 0.0, position.y() - display.bottom()});
    if (std::hypot(dx, dy) > 30 || !_visibleSource().contains(_box)) {
        return false;
    }
    _refineAnchor = _displayTransform().inverted().map(position);
    _refineStart = _box;
    _refineTimer.start(refineDuration());
    emit draftChanged();
    return true;
}

void CvManualEditor::moveRefine(QPointF position)
{
    if (!refineHolding()) {
        return;
    }
    const auto bounds = _visibleSource();
    const QPointF minimum(std::ceil(bounds.left()), std::ceil(bounds.top()));
    const QPointF maximum(std::floor(bounds.right() - _box.width()), std::floor(bounds.bottom() - _box.height()));
    if (maximum.x() < minimum.x() || maximum.y() < minimum.y()) {
        endRefine();
        return;
    }
    const QPointF offset = _displayTransform().inverted().map(position) - _refineAnchor;
    const QPointF raw = _refineStart.topLeft() + offset;
    _box.moveTopLeft(clampPoint(QPointF(qRound(raw.x()), qRound(raw.y())), QRectF(minimum, maximum)));
    emit draftChanged();
}

void CvManualEditor::endRefine()
{
    if (refineHolding()) {
        _refineTimer.stop();
        emit draftChanged();
    }
}

void CvManualEditor::_confirmRefine()
{
    const auto current = _presented();
    if (_controller && current.identity && _drawIdentity && current.identity->runId == _drawIdentity->runId &&
        current.identity->frameId > _drawIdentity->frameId && _visibleSource().contains(_box)) {
        _controller->confirmLive(*current.identity, _box.toRect());
    }
    emit draftChanged();
}
