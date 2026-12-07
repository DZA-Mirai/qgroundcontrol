#pragma once

#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtQmlIntegration/QtQmlIntegration>

#include "CvOperatorController.h"
#include "VideoFramePresentation.h"

class CvVideoOverlay : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVideoSink* videoSink READ videoSink WRITE setVideoSink NOTIFY videoSinkChanged)
    Q_PROPERTY(QVariantList rectangles READ rectangles NOTIFY overlayChanged)
    Q_PROPERTY(bool tracking READ tracking NOTIFY overlayChanged)
    Q_PROPERTY(QRectF searchZone READ searchZone NOTIFY overlayChanged)
    Q_PROPERTY(CvOperatorController* operatorController READ operatorController WRITE setOperatorController
               NOTIFY operatorControllerChanged)

public:
    explicit CvVideoOverlay(QObject* parent = nullptr);

    struct Hit
    {
        VideoFrameIdentity identity;
        qsizetype boxIndex;
        QRect sourceBox;
    };

    QVideoSink* videoSink() const { return _sink; }

    void setVideoSink(QVideoSink* sink);
    CvOperatorController* operatorController() const { return _operatorController; }
    void setOperatorController(CvOperatorController* controller);

    QVariantList rectangles() const { return _rectangles; }

    bool tracking() const { return _tracking; }

    QRectF searchZone() const { return _searchZone; }

    std::optional<Hit> hitTest(QPointF normalizedPosition, bool* ambiguous = nullptr) const;
    Q_INVOKABLE bool hasSearchHit(QPointF normalizedPosition) const;
    Q_INVOKABLE bool prepareSearchHit(QPointF normalizedPosition) const;

    static QRectF normalizedBox(QRect box, QSize sourceSize, const QVideoFrameFormat& format,
                                QtVideo::Rotation rotation, bool mirrored);

signals:
    void videoSinkChanged();
    void overlayChanged();
    void operatorControllerChanged();

private:
    void _updateOverlay();

    QPointer<QVideoSink> _sink;
    QPointer<CvOperatorController> _operatorController;
    std::optional<VideoFrameIdentity> _frame;
    QVideoFrameFormat _format;
    QtVideo::Rotation _rotation = QtVideo::Rotation::None;
    bool _mirrored = false;
    QTimer _expiryTimer;
    QVariantList _rectangles;
    QRectF _searchZone;
    QList<Hit> _hits;
    CvOperatorController::Clock::time_point _expires;
    bool _tracking = false;
};
