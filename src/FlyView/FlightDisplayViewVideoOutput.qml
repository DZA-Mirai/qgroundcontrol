pragma ComponentBehavior: Bound

import QtQuick
import QtMultimedia

import QGroundControl

VideoOutput {
    id: videoOutput
    objectName: "videoContent"
    property bool showCvOverlay: false
    property bool cvObservationsVisible: true
    property bool cvDrawingEnabled: false
    property bool cvRefiningEnabled: false
    property rect cvViewport: Qt.rect(0, 0, width, height)
    property alias cvEditor: editor
    property CvOperatorController cvController: null

    function hasSearchHit(position: point): bool {
        const rect = contentRect
        if (!cvBoxes.item || !cvBoxes.item.showObservations || rect.width <= 0 || rect.height <= 0 ||
                position.x < cvViewport.x || position.x > cvViewport.x + cvViewport.width ||
                position.y < cvViewport.y || position.y > cvViewport.y + cvViewport.height) {
            return false
        }
        const normalized = Qt.point((position.x - rect.x) / rect.width, (position.y - rect.y) / rect.height)
        return cvController ? cvBoxes.item.overlay.prepareSearchHit(normalized)
                            : cvBoxes.item.overlay.hasSearchHit(normalized)
    }

    // Do NOT set `orientation` here — VideoOutput composes orientation on top of the
    // QVideoFrame's own rotation()/mirrored() metadata that qgcqvideosink forwards from
    // GstVideoOrientationMeta. Setting it would double-rotate any stream with orientation tags.

    // videoFit enum: 0=Fit Width, 1=Fit Height, 2=Fill, 3=No Crop. The container
    // handles fit-width/fit-height sizing; only Fill needs the cropping fillMode.
    fillMode: QGroundControl.settingsManager.videoSettings.videoFit.rawValue === 2
              ? VideoOutput.PreserveAspectCrop
              : VideoOutput.PreserveAspectFit

    Loader {
        id: cvBoxes
        anchors.fill: parent
        active: videoOutput.showCvOverlay

        sourceComponent: Item {
            id: graphics
            clip: true
            property alias overlay: cvOverlay
            readonly property bool showObservations: videoOutput.cvObservationsVisible &&
                QGroundControl.settingsManager.videoSettings.showCvOverlay.rawValue

            CvVideoOverlay {
                id: cvOverlay
                videoSink: videoOutput.videoSink
                operatorController: videoOutput.cvController
            }

            Canvas {
                id: zoneOutline
                objectName: "cvSearchZoneOutline"
                anchors.fill: parent
                readonly property rect videoRect: videoOutput.contentRect
                readonly property rect zone: cvOverlay.searchZone
                readonly property rect outline: Qt.rect(videoRect.x + zone.x * videoRect.width,
                    videoRect.y + zone.y * videoRect.height, zone.width * videoRect.width,
                    zone.height * videoRect.height)
                visible: zone.width > 0 && zone.height > 0 &&
                         QGroundControl.settingsManager.videoSettings.showCvSearchZone.rawValue
                onOutlineChanged: requestPaint()
                onVisibleChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    if (!visible)
                        return
                    ctx.strokeStyle = Qt.rgba(1, 1, 1, 0.72)
                    ctx.lineWidth = 1
                    ctx.setLineDash([6, 4])
                    ctx.strokeRect(outline.x, outline.y, outline.width, outline.height)
                }
            }

            Repeater {
                model: cvOverlay.rectangles

                Rectangle {
                    required property rect modelData
                    objectName: "cvObservationBox"
                    visible: graphics.showObservations
                    x: videoOutput.contentRect.x + modelData.x * videoOutput.contentRect.width
                    y: videoOutput.contentRect.y + modelData.y * videoOutput.contentRect.height
                    width: modelData.width * videoOutput.contentRect.width
                    height: modelData.height * videoOutput.contentRect.height
                    color: "transparent"
                    border.color: cvOverlay.tracking ? "#ffb424" : "#30e8ff"
                    border.width: cvOverlay.tracking ? 3 : 2
                }
            }
        }
    }

    CvManualEditor {
        id: editor
        controller: videoOutput.cvController
        liveSink: frozenLayer.active ? videoOutput.videoSink : null
        frozenSink: frozenLayer.item ? frozenLayer.item.sink : null
        videoWindow: frozenLayer.active ? videoOutput.Window.window : null
        viewport: videoOutput.cvViewport
        contentRect: frozenLayer.item && frozen ? frozenLayer.item.snapshotRect : videoOutput.contentRect
    }

    Loader {
        id: frozenLayer
        anchors.fill: parent
        active: videoOutput.showCvOverlay && (editor.demoEnabled ||
                (!!videoOutput.cvController && videoOutput.cvController.manualSession))

        sourceComponent: Item {
            property alias sink: frozenOutput.videoSink
            // The first drag already owns the snapshot while VideoOutput still
            // has an empty frame's contentRect. Fit the new frame's oriented size.
            readonly property rect snapshotRect: {
                const frameWidth = frozenOutput.implicitWidth
                const frameHeight = frozenOutput.implicitHeight
                if (frameWidth <= 0 || frameHeight <= 0)
                    return videoOutput.contentRect

                const scaleX = width / frameWidth
                const scaleY = height / frameHeight
                const scale = frozenOutput.fillMode === VideoOutput.PreserveAspectCrop
                            ? Math.max(scaleX, scaleY) : Math.min(scaleX, scaleY)
                const fittedWidth = frameWidth * scale
                const fittedHeight = frameHeight * scale
                return Qt.rect((width - fittedWidth) / 2, (height - fittedHeight) / 2, fittedWidth, fittedHeight)
            }

            Rectangle {
                anchors.fill: parent
                color: "black"
                visible: editor.frozen

                VideoOutput {
                    id: frozenOutput
                    objectName: "cvFrozenVideo"
                    anchors.fill: parent
                    fillMode: videoOutput.fillMode
                }
            }
            CvRegionEditor {
                editor: videoOutput.cvEditor
                drawingEnabled: videoOutput.cvDrawingEnabled
                refiningEnabled: videoOutput.cvRefiningEnabled
            }
        }
    }

    Connections {
        enabled: frozenLayer.active
        target: QGroundControl.videoManager
        function onIsStreamSourceChanged() {
            editor.invalidate()
            if (videoOutput.cvController && videoOutput.cvController.manualSession)
                videoOutput.cvController.exitManual()
        }
        function onDecodingChanged() {
            if (!QGroundControl.videoManager.decoding)
                editor.invalidate()
        }
    }

    Connections {
        target: QGroundControl.videoManager
        function onImageFileChanged(filename) {
            videoOutput.grabToImage(function(result) {
                if (!result.saveToFile(filename)) {
                    console.error('Error capturing video frame');
                }
            });
        }
    }
}
