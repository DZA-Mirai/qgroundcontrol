pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls

Rectangle {
    id: root
    objectName: networked ? "cvOperatorPanel" : "cvOperatorDemo"
    required property CvManualEditor editor
    required property bool primary
    required property bool decoding
    property CvOperatorController controller: null
    readonly property bool networked: controller !== null

    enum Phase { Search, Track, Manual, Draw, Refine, Catchup, Waiting, Unavailable }
    property int phase: decoding ? CvOperatorDemo.Search : CvOperatorDemo.Unavailable
    readonly property int displayPhase: networked ? (controller.online ? controller.mode : CvOperatorDemo.Unavailable) : phase
    property bool drawExpired: false
    readonly property bool observationsVisible: networked || phase === CvOperatorDemo.Search
    readonly property bool manualPhase: phase >= CvOperatorDemo.Manual && phase <= CvOperatorDemo.Catchup
    readonly property bool drawingEnabled: !networked && primary && decoding &&
                                           (phase === CvOperatorDemo.Manual || phase === CvOperatorDemo.Draw)
    readonly property bool canSelectSearchBox: primary && decoding && (networked
                                               ? controller.remoteControlAllowed && !controller.waiting &&
                                                 controller.mode === CvOperatorController.Search
                                               : observationsVisible)
    readonly property int drawTenths: editor ? Math.ceil(editor.remainingMs / 100) : 0
    property real refineFraction: 0

    implicitWidth: controls.implicitWidth + 2 * padding
    implicitHeight: controls.implicitHeight + 2 * padding
    readonly property real padding: ScreenTools.defaultFontPixelWidth
    radius: ScreenTools.defaultBorderRadius
    color: "#df192228"
    border.color: "#65808a"

    function setIdle(nextPhase: int) {
        advance.stop()
        refineClock.stop()
        phase = nextPhase
        drawExpired = false
        editor.release()
    }

    function enterManual(): bool {
        if (networked || !canSelectSearchBox)
            return false
        setIdle(CvOperatorDemo.Manual)
        return true
    }

    function confirmDraw(): bool {
        if (networked || phase !== CvOperatorDemo.Draw || !editor.canConfirm)
            return false
        phase = CvOperatorDemo.Refine
        editor.resumeVideo()
        refineFraction = 1
        refineClock.start()
        advance.restart()
        return true
    }

    function selectSearchBox(): bool {
        if (networked) {
            controller.sendSelection()
            return true
        }
        if (!canSelectSearchBox)
            return false
        drawExpired = false
        phase = CvOperatorDemo.Waiting
        advance.restart()
        return true
    }

    onPrimaryChanged: {
        if (!networked && !primary && manualPhase)
            setIdle(CvOperatorDemo.Search)
    }
    onDecodingChanged: {
        if (!networked && editor)
            setIdle(decoding ? CvOperatorDemo.Search : CvOperatorDemo.Unavailable)
    }

    Connections {
        target: root.editor
        enabled: !root.networked
        function onFrozenChanged() {
            if (root.editor.frozen && root.phase === CvOperatorDemo.Manual)
                root.phase = CvOperatorDemo.Draw
            else if (!root.editor.frozen && root.phase === CvOperatorDemo.Draw)
                root.setIdle(CvOperatorDemo.Search)
        }
        function onTimedOut() { root.drawExpired = true }
    }

    Timer {
        id: advance
        interval: root.phase === CvOperatorDemo.Refine && root.editor ? root.editor.refineDuration :
                  root.phase === CvOperatorDemo.Catchup ? 900 : 600
        onTriggered: {
            if (root.phase === CvOperatorDemo.Refine) {
                root.phase = CvOperatorDemo.Catchup
                restart()
            } else {
                root.setIdle(CvOperatorDemo.Track)
            }
        }
    }

    NumberAnimation {
        id: refineClock
        target: root
        property: "refineFraction"
        to: 0
        duration: root.editor ? root.editor.refineDuration : 0
    }

    ColumnLayout {
        id: controls
        anchors.fill: parent
        anchors.margins: root.padding
        spacing: root.padding / 2

        RowLayout {
            spacing: root.padding

            QGCLabel {
                objectName: "cvOperatorMode"
                color: "white"
                font.bold: true
                font.pointSize: root.primary ? ScreenTools.defaultFontPointSize : ScreenTools.smallFontPointSize
                text: {
                    const status = [qsTr("Search"), qsTr("Track"), qsTr("Manual"), qsTr("Draw region"), qsTr("Refine"),
                                    qsTr("Catch up"), qsTr("Waiting"), qsTr("CV offline")][root.displayPhase]
                    if (root.networked)
                        return root.controller.online ? qsTr("CV · %1").arg(status) : status
                    return qsTr("CV demo · %1").arg(status)
                }
            }

            QGCLabel {
                color: "white"
                visible: !root.networked && root.primary && (root.phase === CvOperatorDemo.Draw || root.phase === CvOperatorDemo.Refine)
                text: qsTr("%1 s").arg((root.phase === CvOperatorDemo.Draw
                                      ? root.drawTenths / 10
                                      : (root.editor ? root.editor.refineDuration : 0) * root.refineFraction / 1000).toFixed(1))
            }

            QGCButton {
                objectName: "cvSearchMode"
                visible: root.primary
                enabled: root.networked ? root.controller.remoteControlAllowed && !root.controller.waiting &&
                                            root.controller.mode === CvOperatorController.Track : root.decoding
                primary: root.displayPhase === CvOperatorDemo.Search
                text: qsTr("Search")
                onClicked: {
                    if (root.networked)
                        root.controller.stopTrack()
                    else
                        root.setIdle(CvOperatorDemo.Search)
                }
            }

            QGCButton {
                objectName: "cvManualRegion"
                visible: root.primary
                enabled: !root.networked && root.canSelectSearchBox
                primary: !root.networked && root.manualPhase
                text: root.networked ? qsTr("Manual unavailable") : qsTr("Manual")
                onClicked: root.enterManual()
            }

            QGCButton {
                objectName: "cvConfirmRegion"
                visible: !root.networked && root.primary && root.phase === CvOperatorDemo.Draw
                enabled: !!root.editor && root.editor.canConfirm
                text: qsTr("Done")
                primary: true
                onClicked: root.confirmDraw()
            }

            QGCButton {
                objectName: "cvCancelRegion"
                visible: !root.networked && root.primary && (root.phase === CvOperatorDemo.Waiting || root.manualPhase)
                text: qsTr("Cancel")
                onClicked: root.setIdle(CvOperatorDemo.Search)
            }
        }

        QGCLabel {
            visible: !root.networked && root.primary && (root.drawExpired || root.phase === CvOperatorDemo.Manual)
            color: "white"
            text: root.drawExpired ? qsTr("Editing time expired") : qsTr("Draw a region on the video")
        }

        QGCLabel {
            objectName: "cvOperatorAccess"
            visible: root.networked && root.controller.online && !root.controller.remoteControlAllowed
            color: "white"
            text: qsTr("Local preview has control")
        }

        QGCLabel {
            objectName: "cvOperatorFeedback"
            visible: root.networked && root.primary && text.length > 0
            color: "white"
            text: root.networked ? root.controller.feedback : ""
        }
    }
}
