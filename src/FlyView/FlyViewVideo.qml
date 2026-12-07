pragma ComponentBehavior: Bound

import QtQuick

import QGroundControl
import QGroundControl.Controls

Item {
    id: _root

    property Item pipView
    property Item pipState: videoPipState
    property real topInset: 0
    readonly property bool mainVideo: pipState.state === pipState.fullState
    readonly property bool editingVideo: !!cvDemo.item && (cvDemo.item.drawingEnabled || cvDemo.item.refiningEnabled)
    readonly property alias cvController: operatorController
    readonly property bool operatorDemo: !!videoStreaming.cvEditor && videoStreaming.cvEditor.demoEnabled

    CvOperatorController {
        id: operatorController
    }

    PipState {
        id:         videoPipState
        pipView:    _root.pipView
        isDark:     true

        onWindowAboutToOpen: {
            QGroundControl.videoManager.stopVideo()
            videoStartDelay.start()
        }

        onWindowAboutToClose: {
            QGroundControl.videoManager.stopVideo()
            videoStartDelay.start()
        }

        onStateChanged: {
            if (pipState.state !== pipState.fullState) {
                QGroundControl.videoManager.fullScreen = false
            }
        }
    }

    Timer {
        id:           videoStartDelay
        interval:     2000;
        running:      false
        repeat:       false
        onTriggered:  QGroundControl.videoManager.startVideo()
    }

    //-- Video Streaming
    FlightDisplayViewVideo {
        id:             videoStreaming
        anchors.fill:   parent
        useSmallFont:   _root.pipState.state !== _root.pipState.fullState
        visible:        QGroundControl.videoManager.isStreamSource || QGroundControl.videoManager.isUvc
        cvObservationsVisible: !cvDemo.item || cvDemo.item.observationsVisible
        cvDrawingEnabled: !!cvDemo.item && cvDemo.item.drawingEnabled
        cvRefiningEnabled: !!cvDemo.item && cvDemo.item.refiningEnabled
        cvController: !_root.operatorDemo && operatorController.active ? operatorController : null
    }

    QGCLabel {
        text: qsTr("Double-click to exit full screen")
        font.pointSize: ScreenTools.largeFontPointSize
        visible: QGroundControl.videoManager.fullScreen
        anchors.centerIn: parent

        onVisibleChanged: {
            if (visible) {
                labelAnimation.start()
            }
        }

        PropertyAnimation on opacity {
            id: labelAnimation
            duration: 10000
            from: 1.0
            to: 0.0
            easing.type: Easing.InExpo
        }
    }

    OnScreenGimbalController {
        id:                      onScreenGimbalController
        anchors.fill:            parent
        cameraTrackingEnabled:   !!(videoStreaming._camera && videoStreaming._camera.trackingEnabled)
    }

    OnScreenCameraTrackingController {
        id:                      cameraTrackingController
        anchors.fill:            parent
        camera:                  videoStreaming._camera
        videoWidth:              videoStreaming.getWidth()
        videoHeight:             videoStreaming.getHeight()
    }

    MouseArea {
        id:                         flyViewVideoMouseArea
        anchors.fill:               parent
        enabled:                    _root.mainVideo && !_root.editingVideo

        property real _pressX:      0
        property real _pressY:      0
        property bool _dragging:    false
        property bool _doubleClicked: false
        readonly property real _dragThreshold: 10

        // Defer single-click handling so a double-click (fullscreen toggle) doesn't also
        // fire an unintended gimbal click-to-point/tracking command on its first click.
        Timer {
            id:         singleClickTimer
            interval:   Qt.styleHints.mouseDoubleClickInterval
            repeat:     false

            property real clickX: 0
            property real clickY: 0
            property bool cvSearchHit: false

            onTriggered: {
                if (cvSearchHit) {
                    if (cvDemo.item)
                        cvDemo.item.selectSearchBox()
                    return
                }
                onScreenGimbalController.mouseClicked(clickX, clickY)
                cameraTrackingController.mouseClicked(clickX, clickY)
            }
        }

        onDoubleClicked: {
            // Fires on the second press of a double-click. The second release still emits
            // onReleased, so flag it to prevent re-arming the single-click timer.
            _doubleClicked = true
            singleClickTimer.stop()
            QGroundControl.videoManager.fullScreen = !QGroundControl.videoManager.fullScreen
        }

        onPressed: (mouse) => {
            _pressX = mouse.x
            _pressY = mouse.y
            _dragging = false
            // Clear any stale flag (e.g. double-click followed by drag releases through the
            // drag branch without consuming it). Safe: pressed is emitted before doubleClicked.
            _doubleClicked = false
        }

        onPositionChanged: (mouse) => {
            if (!_dragging && (Math.abs(mouse.x - _pressX) >= _dragThreshold || Math.abs(mouse.y - _pressY) >= _dragThreshold)) {
                _dragging = true
                onScreenGimbalController.mouseDragStart(_pressX, _pressY)
                cameraTrackingController.mouseDragStart(_pressX, _pressY)
            }
            if (_dragging) {
                onScreenGimbalController.mouseDragPositionChanged(mouse.x, mouse.y)
                cameraTrackingController.mouseDragPositionChanged(mouse.x, mouse.y)
            }
        }

        onReleased: (mouse) => {
            if (_dragging) {
                onScreenGimbalController.mouseDragEnd()
                cameraTrackingController.mouseDragEnd(mouse.x, mouse.y)
            } else if (_doubleClicked) {
                // Second release of a double-click - fullscreen toggle already handled
                _doubleClicked = false
            } else {
                singleClickTimer.clickX = mouse.x
                singleClickTimer.clickY = mouse.y
                singleClickTimer.cvSearchHit = !!cvDemo.item && cvDemo.item.canSelectSearchBox &&
                                                  videoStreaming.hasSearchHit(Qt.point(mouse.x, mouse.y))
                if (singleClickTimer.cvSearchHit && cvDemo.item.networked &&
                        !QGroundControl.multiVehicleManager.activeVehicle && !QGroundControl.videoManager.fullScreen) {
                    // The stock fullscreen toggle cannot enter fullscreen without a Vehicle.
                    singleClickTimer.stop()
                    cvDemo.item.selectSearchBox()
                } else {
                    singleClickTimer.restart()
                }
            }
            _dragging = false
        }
    }

    onEditingVideoChanged: {
        if (editingVideo)
            singleClickTimer.stop()
    }

    ProximityRadarVideoView{
        anchors.fill:   parent
        vehicle:        QGroundControl.multiVehicleManager.activeVehicle
    }

    ObstacleDistanceOverlayVideo {
        id: obstacleDistance
        showText: pipState.state === pipState.fullState
    }

    Loader {
        id: cvDemo
        active: _root.operatorDemo || operatorController.active
        visible: _root.operatorDemo ? videoStreaming.visible : QGroundControl.videoManager.hasVideo
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: _root.mainVideo ? _root.topInset + ScreenTools.defaultFontPixelHeight / 2 : 0

        sourceComponent: CvOperatorDemo {
            editor: videoStreaming.cvEditor
            primary: _root.mainVideo && _root.visible && videoStreaming.visible
            decoding: QGroundControl.videoManager.decoding
            controller: _root.operatorDemo ? null : operatorController
        }
    }
}
