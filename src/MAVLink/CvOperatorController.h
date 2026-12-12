#pragma once

#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QRect>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtQmlIntegration/QtQmlIntegration>
#include <chrono>
#include <optional>
#include <utility>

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
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY stateChanged)
    Q_PROPERTY(bool manualSession READ manualSession NOTIFY stateChanged)
    Q_PROPERTY(bool waiting READ waiting NOTIFY requestChanged)
    Q_PROPERTY(bool interruptible READ interruptible NOTIFY requestChanged)
    Q_PROPERTY(QStringList detectionGroups READ detectionGroups NOTIFY detectionGroupsChanged)
    Q_PROPERTY(bool applyingDetectionGroups READ applyingDetectionGroups NOTIFY requestChanged)
    Q_PROPERTY(QString feedback READ feedback NOTIFY feedbackChanged)

public:
    enum Mode
    {
        Search,
        Track,
        Manual,
        Draw,
        Refine,
        Catchup,
        ManualFailed,
        ManualTrack
    };
    Q_ENUM(Mode)
    using Clock = std::chrono::steady_clock;
    static constexpr int kRequestTimeoutMs = 3000;

    explicit CvOperatorController(QObject* parent = nullptr);

    bool active() const { return _requested || _hasState; }
    bool online() const { return _stateTimer.isActive(); }
    bool remoteControlAllowed() const { return online() && _remoteAllowed; }
    Mode mode() const { return _mode; }

    QSize sourceSize() const { return _sourceSize; }

    bool manualSession() const { return online() && _mode >= Manual && _operationId != 0; }

    quint64 operationId() const { return _operationId; }

    quint64 runId() const { return _runId; }

    int drawRemainingMs() const;
    bool waiting() const { return _pending.has_value(); }

    bool interruptible() const;
    QString feedback() const { return _feedback; }

    QStringList detectionGroups() const;

    bool applyingDetectionGroups() const { return _pending && _pending->detectionGroups != 0; }

    Q_INVOKABLE bool setDetectionGroups(const QStringList& groups);

    bool allowsObservation(quint64 runId, bool tracking) const;
    bool prepareSelection(VideoFrameIdentity identity, qsizetype index, const QRect& box,
                          Clock::time_point expires);
    void prepareAmbiguousSelection();
    Q_INVOKABLE void sendSelection();
    Q_INVOKABLE void stopTrack();
    Q_INVOKABLE void enterManual();
    Q_INVOKABLE void exitManual();
    Q_INVOKABLE void retryManual();
    bool beginDraw(VideoFrameIdentity identity);
    bool saveTemplate(const QRect& box);
    bool confirmLive(VideoFrameIdentity identity, const QRect& box);

signals:
    void stateChanged();
    void requestChanged();
    void requestFinished(bool completed);
    void feedbackChanged();
    void detectionGroupsChanged();
    void detectionGroupsError(const QString& message);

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
        uint8_t action;
        uint16_t detectionGroups;
        bool accepted = false;
        bool completed = false;
    };

    void _receive(LinkInterface* link, const mavlink_message_t& message);
    bool _send(uint8_t action, quint64 operationId = 0, quint64 frameId = 0, const QRect& box = {}, uint8_t index = 0,
               uint16_t groupMask = 0);
    void _setFeedback(const QString& feedback, bool fromState = false);
    void _finish(const QString& feedback, bool completed = false);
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
    uint16_t _detectionGroups = 0;
    quint64 _operationId = 0;
    QSize _sourceSize;
    Clock::time_point _drawDeadline;
    uint8_t _stateReason = 0;
    std::optional<Selection> _prepared;
    bool _ambiguousSelection = false;
    std::optional<Pending> _pending;
    QString _feedback;
    bool _feedbackFromState = false;
};
