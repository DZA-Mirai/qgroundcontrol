#pragma once

#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtQmlIntegration/QtQmlIntegration>

#include "VideoFramePresentation.h"

class CvVideoOverlay : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVideoSink* videoSink READ videoSink WRITE setVideoSink NOTIFY videoSinkChanged)
    Q_PROPERTY(QVariantList rectangles READ rectangles NOTIFY overlayChanged)
    Q_PROPERTY(bool tracking READ tracking NOTIFY overlayChanged)

public:
    explicit CvVideoOverlay(QObject* parent = nullptr);

    QVideoSink* videoSink() const { return _sink; }

    void setVideoSink(QVideoSink* sink);

    QVariantList rectangles() const { return _rectangles; }

    bool tracking() const { return _tracking; }

    static QRectF normalizedBox(QRect box, QSize sourceSize, const QVideoFrameFormat& format,
                                QtVideo::Rotation rotation, bool mirrored);

signals:
    void videoSinkChanged();
    void overlayChanged();

private:
    void _updateOverlay();

    QPointer<QVideoSink> _sink;
    std::optional<VideoFrameIdentity> _frame;
    QVideoFrameFormat _format;
    QtVideo::Rotation _rotation = QtVideo::Rotation::None;
    bool _mirrored = false;
    QTimer _expiryTimer;
    QVariantList _rectangles;
    bool _tracking = false;
};
