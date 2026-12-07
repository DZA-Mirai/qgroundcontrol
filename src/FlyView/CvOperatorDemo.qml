pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import QGroundControl
import QGroundControl.Controls

Rectangle {
    id: root
    objectName: "cvOperatorDemo"
    required property CvManualEditor editor
    required property bool primary
    required property bool decoding

    enum Phase { Search, Track, Manual, Draw, Refine, Catchup, Waiting, Unavailable }
    property int phase: decoding ? CvOperatorDemo.Search : CvOperatorDemo.Unavailable
    property bool drawExpired: false
    readonly property bool observationsVisible: phase === CvOperatorDemo.Search
    readonly property bool manualPhase: phase >= CvOperatorDemo.Manual && phase <= CvOperatorDemo.Catchup
    readonly property bool drawingEnabled: primary && decoding &&
                                           (phase === CvOperatorDemo.Manual || phase === CvOperatorDemo.Draw)
    readonly property bool canSelectSearchBox: primary && decoding && observationsVisible
    readonly property int drawTenths: Math.ceil(editor.remainingMs / 100)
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
        if (!canSelectSearchBox)
            return false
        setIdle(CvOperatorDemo.Manual)
        return true
    }

    function confirmDraw(): bool {
        if (phase !== CvOperatorDemo.Draw || !editor.canConfirm)
            return false
        phase = CvOperatorDemo.Refine
        editor.resumeVideo()
        refineFraction = 1
        refineClock.start()
        advance.restart()
        return true
    }

    function selectSearchBox(): bool {
        if (!canSelectSearchBox)
            return false
        drawExpired = false
        phase = CvOperatorDemo.Waiting
        advance.restart()
        return true
    }

    onPrimaryChanged: {
        if (!primary && manualPhase)
            setIdle(CvOperatorDemo.Search)
    }
    onDecodingChanged: {
        if (editor)
            setIdle(decoding ? CvOperatorDemo.Search : CvOperatorDemo.Unavailable)
    }

    Connections {
        target: root.editor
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
        interval: root.phase === CvOperatorDemo.Refine ? root.editor.refineDuration :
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
        duration: root.editor.refineDuration
    }

    ColumnLayout {
        id: controls
        anchors.fill: parent
        anchors.margins: root.padding
        spacing: root.padding / 2

        RowLayout {
            spacing: root.padding

            QGCLabel {
                color: "white"
                font.bold: true
                font.pointSize: root.primary ? ScreenTools.defaultFontPointSize : ScreenTools.smallFontPointSize
                text: {
                    const status = [qsTr("Search"), qsTr("Track"), qsTr("Manual"), qsTr("Draw region"), qsTr("Refine"),
                                    qsTr("Catch up"), qsTr("Waiting"), qsTr("CV offline")][root.phase]
                    return qsTr("CV demo · %1").arg(status)
                }
            }

            QGCLabel {
                color: "white"
                visible: root.primary && (root.phase === CvOperatorDemo.Draw || root.phase === CvOperatorDemo.Refine)
                text: qsTr("%1 s").arg((root.phase === CvOperatorDemo.Draw
                                      ? root.drawTenths / 10
                                      : root.editor.refineDuration * root.refineFraction / 1000).toFixed(1))
            }

            QGCButton {
                objectName: "cvSearchMode"
                visible: root.primary
                enabled: root.decoding
                primary: root.phase === CvOperatorDemo.Search
                text: qsTr("Search")
                onClicked: root.setIdle(CvOperatorDemo.Search)
            }

            QGCButton {
                objectName: "cvManualRegion"
                visible: root.primary
                enabled: root.canSelectSearchBox
                primary: root.manualPhase
                text: qsTr("Manual")
                onClicked: root.enterManual()
            }

            QGCButton {
                objectName: "cvConfirmRegion"
                visible: root.primary && root.phase === CvOperatorDemo.Draw
                enabled: root.editor.canConfirm
                text: qsTr("Done")
                primary: true
                onClicked: root.confirmDraw()
            }

            QGCButton {
                objectName: "cvCancelRegion"
                visible: root.primary && (root.phase === CvOperatorDemo.Waiting || root.manualPhase)
                text: qsTr("Cancel")
                onClicked: root.setIdle(CvOperatorDemo.Search)
            }
        }

        QGCLabel {
            visible: root.primary && (root.drawExpired || root.phase === CvOperatorDemo.Manual)
            color: "white"
            text: root.drawExpired ? qsTr("Editing time expired") : qsTr("Draw a region on the video")
        }
    }
}
