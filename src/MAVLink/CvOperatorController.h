#pragma once

#include <chrono>
#include <optional>
#include <utility>

#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QRect>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtQmlIntegration/QtQmlIntegration>

#include "MAVLinkMessageType.h"
#include "VideoFramePresentation.h"

class LinkInterface;

class CvOperatorController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    Q_PROPERTY(bool online READ online NOTIFY stateChanged)
    Q_PROPERTY(bool remoteControlAllowed READ remoteControlAllowed NOTIFY stateChanged)
    Q_PROPERTY(Mode mode READ mode NOTIFY stateChanged)
    Q_PROPERTY(bool waiting READ waiting NOTIFY requestChanged)
    Q_PROPERTY(QString feedback READ feedback NOTIFY requestChanged)

public:
    enum Mode { Search, Track, Manual };
    Q_ENUM(Mode)
    using Clock = std::chrono::steady_clock;

    explicit CvOperatorController(QObject* parent = nullptr);

    bool active() const { return _requested || _hasState; }
    bool online() const { return _stateTimer.isActive(); }
    bool remoteControlAllowed() const { return online() && _remoteAllowed; }
    Mode mode() const { return _mode; }
    bool waiting() const { return _pending.has_value(); }
    QString feedback() const { return _feedback; }

    bool allowsObservation(quint64 runId, bool tracking) const;
    bool prepareSelection(VideoFrameIdentity identity, qsizetype index, const QRect& box,
                          Clock::time_point expires);
    void prepareAmbiguousSelection();
    Q_INVOKABLE void sendSelection();
    Q_INVOKABLE void stopTrack();

signals:
    void stateChanged();
    void requestChanged();

private:
    struct Selection {
        VideoFrameIdentity identity;
        qsizetype index;
        QRect box;
        Clock::time_point expires;
    };
    struct Pending {
        quint64 runId;
        quint64 requestId;
    };

    void _receive(LinkInterface* link, const mavlink_message_t& message);
    void _send(uint8_t action, const Selection* selection = nullptr);
    void _finish(const QString& feedback);
    void _offline();

    const bool _requested;
    std::optional<std::pair<uint8_t, uint8_t>> _source;
    QPointer<LinkInterface> _link;
    QMetaObject::Connection _disconnected;
    QMetaObject::Connection _destroyed;
    QTimer _stateTimer;
    QTimer _requestTimer;
    bool _hasState = false;
    bool _remoteAllowed = false;
    Mode _mode = Search;
    quint64 _runId = 0;
    std::optional<quint64> _previousRunId;
    quint32 _stateSeq = 0;
    quint64 _operationId = 0;
    std::optional<Selection> _prepared;
    bool _ambiguousSelection = false;
    std::optional<Pending> _pending;
    QString _feedback;
};
