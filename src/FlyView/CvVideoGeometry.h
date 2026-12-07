#pragma once

#include <QtGui/QTransform>
#include <QtMultimedia/QVideoFrameFormat>
#include <algorithm>

namespace CvVideoGeometry {
inline QRect sourceCrop(QSize source, QSize video)
{
    const QSize expected(std::min(source.width(), 1920) & ~1, std::min(source.height(), 1080) & ~1);
    if (video.isEmpty() || video != expected) {
        return {};
    }
    return QRect(QPoint((source.width() - video.width()) / 2, (source.height() - video.height()) / 2), video);
}

inline QTransform orientation(QtVideo::Rotation rotation, bool mirrored)
{
    // Forward transform in the unit square. Qt applies mirroring after rotation.
    QTransform transform;
    switch (rotation) {
        case QtVideo::Rotation::None:
            break;
        case QtVideo::Rotation::Clockwise90:
            transform = QTransform(0, 1, -1, 0, 1, 0);
            break;
        case QtVideo::Rotation::Clockwise180:
            transform = QTransform(-1, 0, 0, -1, 1, 1);
            break;
        case QtVideo::Rotation::Clockwise270:
            transform = QTransform(0, -1, 1, 0, 0, 1);
            break;
    }
    return mirrored ? transform * QTransform(-1, 0, 0, 1, 1, 0) : transform;
}

inline QTransform frameOrientation(const QVideoFrameFormat& format, QtVideo::Rotation rotation, bool mirrored)
{
    const QTransform scan =
        format.scanLineDirection() == QVideoFrameFormat::BottomToTop ? QTransform(1, 0, 0, -1, 0, 1) : QTransform();
    return scan * orientation(format.rotation(), format.isMirrored()) * orientation(rotation, mirrored);
}

inline QTransform toDisplay(const QRectF& source, const QRectF& content, const QTransform& orientation)
{
    return QTransform::fromTranslate(-source.x(), -source.y()) *
           QTransform::fromScale(1 / source.width(), 1 / source.height()) * orientation *
           QTransform::fromScale(content.width(), content.height()) *
           QTransform::fromTranslate(content.x(), content.y());
}
}  // namespace CvVideoGeometry
