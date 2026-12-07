#pragma once

#include <QtCore/QDeadlineTimer>
#include <QtCore/QMutex>
#include <QtCore/QTimer>
#include <QtGui/QTransform>
#include <QtQmlIntegration/QtQmlIntegration>
#include <QtQuick/QQuickWindow>

#include "VideoFramePresentation.h"

class CvManualEditor : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool demoEnabled READ demoEnabled CONSTANT)
    Q_PROPERTY(int refineDuration READ refineDuration CONSTANT)
    Q_PROPERTY(QVideoSink* liveSink READ liveSink WRITE setLiveSink NOTIFY liveSinkChanged)
    Q_PROPERTY(QVideoSink* frozenSink READ frozenSink WRITE setFrozenSink NOTIFY frozenSinkChanged)
    Q_PROPERTY(QQuickWindow* videoWindow READ videoWindow WRITE setVideoWindow NOTIFY videoWindowChanged)
    Q_PROPERTY(QRectF contentRect READ contentRect WRITE setContentRect NOTIFY geometryChanged)
    Q_PROPERTY(QRectF viewport READ viewport WRITE setViewport NOTIFY geometryChanged)
    Q_PROPERTY(QRectF visibleVideo READ visibleVideo NOTIFY geometryChanged)
    Q_PROPERTY(QRectF displayBox READ displayBox NOTIFY draftChanged)
    Q_PROPERTY(bool canConfirm READ canConfirm NOTIFY draftChanged)
    Q_PROPERTY(bool frozen READ frozen NOTIFY frozenChanged)
    Q_PROPERTY(int remainingMs READ remainingMs NOTIFY remainingChanged)

public:
    explicit CvManualEditor(QObject* parent = nullptr);
    static bool demoEnabled();
    int refineDuration() const;

    QVideoSink* liveSink() const { return _liveSink; }

    QVideoSink* frozenSink() const { return _frozenSink; }

    QQuickWindow* videoWindow() const { return _window; }

    QRectF contentRect() const { return _content; }

    QRectF viewport() const { return _viewport; }

    QRectF visibleVideo() const { return _content.intersected(_viewport); }

    QRectF displayBox() const;
    bool canConfirm() const;

    bool frozen() const { return _timer.isActive(); }

    int remainingMs() const;

    std::optional<VideoFrameIdentity> frozenIdentity() const { return _frozenIdentity; }

    QRectF sourceBox() const { return _box; }

    void setLiveSink(QVideoSink* sink);
    void setFrozenSink(QVideoSink* sink);
    void setVideoWindow(QQuickWindow* window);
    void setContentRect(const QRectF& rect);
    void setViewport(const QRectF& rect);

    bool freeze();
    Q_INVOKABLE void resumeVideo();
    Q_INVOKABLE void release();
    Q_INVOKABLE void invalidate();
    Q_INVOKABLE bool beginDrag(QPointF position, qreal handleRadius);
    Q_INVOKABLE void drag(QPointF position);
    Q_INVOKABLE void endDrag();
    Q_INVOKABLE void cancelDrag();

signals:
    void liveSinkChanged();
    void frozenSinkChanged();
    void videoWindowChanged();
    void geometryChanged();
    void draftChanged();
    void frozenChanged();
    void remainingChanged();
    void timedOut();

private:
    struct Frame
    {
        QVideoFrame pixels;
        std::optional<VideoFrameIdentity> identity;
    };
    enum class Drag
    {
        None,
        Draw,
        Move,
        Resize
    };

    QTransform _displayTransform() const;
    QRectF _visibleSource() const;
    void _geometryChanged();

    QPointer<QVideoSink> _liveSink;
    QPointer<QVideoSink> _frozenSink;
    QPointer<QQuickWindow> _window;
    // _live is written on the GUI thread and sampled during scene-graph synchronization.
    Frame _live;
    Frame _synchronized;
    QMutex _frameMutex;
    std::optional<VideoFrameIdentity> _frozenIdentity;
    QRect _crop;
    QTransform _orientation;
    QRectF _content;
    QRectF _viewport;
    QRectF _box;
    QRectF _originalBox;
    QPointF _dragAnchor;
    QPointF _oppositeCorner;
    Drag _drag = Drag::None;
    QDeadlineTimer _deadline;
    QTimer _timer;
};
