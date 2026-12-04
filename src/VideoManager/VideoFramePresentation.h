#pragma once

#include <QtCore/QPointer>
#include <QtCore/QVariant>
#include <QtMultimedia/QVideoFrame>
#include <QtMultimedia/QVideoSink>
#include <optional>

struct VideoFrameIdentity
{
    quint64 runId = 0;
    quint64 frameId = 0;
};

namespace VideoFramePresentation {
struct IdentifiedFrame
{
    QVideoFrame frame;
    VideoFrameIdentity identity;
};
}  // namespace VideoFramePresentation

Q_DECLARE_METATYPE(VideoFramePresentation::IdentifiedFrame)

namespace VideoFramePresentation {
inline constexpr char kFrameProperty[] = "qgcIdentifiedVideoFrame";

// On the sink's thread. The sidecar is available only during delivery of this frame;
// VideoOutput and other consumers handle videoFrameChanged in the same GUI dispatch.
inline void deliver(QVideoSink* sink, const QVideoFrame& frame, std::optional<VideoFrameIdentity> identity)
{
    if (!identity) {
        sink->setVideoFrame(frame);
        return;
    }

    const QPointer<QVideoSink> guard(sink);
    const QVariant previous = sink->property(kFrameProperty);
    sink->setProperty(kFrameProperty, QVariant::fromValue(IdentifiedFrame{frame, *identity}));
    if (guard) {
        sink->setVideoFrame(frame);
    }
    if (guard) {
        sink->setProperty(kFrameProperty, previous);
    }
}

inline std::optional<VideoFrameIdentity> identityFor(const QVideoSink* sink, const QVideoFrame& frame)
{
    const QVariant value = sink->property(kFrameProperty);
    if (value.isValid() && frame.isValid()) {
        const auto presented = value.value<IdentifiedFrame>();
        if (presented.frame == frame) {
            return presented.identity;
        }
    }
    return std::nullopt;
}
}  // namespace VideoFramePresentation
