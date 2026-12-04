pragma ComponentBehavior: Bound

import QtQuick
import QtMultimedia

import QGroundControl

VideoOutput {
    id: videoOutput
    objectName: "videoContent"
    property bool showCvOverlay: false

    // Do NOT set `orientation` here — VideoOutput composes orientation on top of the
    // QVideoFrame's own rotation()/mirrored() metadata that qgcqvideosink forwards from
    // GstVideoOrientationMeta. Setting it would double-rotate any stream with orientation tags.

    // videoFit enum: 0=Fit Width, 1=Fit Height, 2=Fill, 3=No Crop. The container
    // handles fit-width/fit-height sizing; only Fill needs the cropping fillMode.
    fillMode: QGroundControl.settingsManager.videoSettings.videoFit.rawValue === 2
              ? VideoOutput.PreserveAspectCrop
              : VideoOutput.PreserveAspectFit

    Loader {
        anchors.fill: parent
        active: videoOutput.showCvOverlay
        visible: QGroundControl.settingsManager.videoSettings.showCvOverlay.rawValue

        sourceComponent: Item {
            clip: true

            CvVideoOverlay {
                id: cvOverlay
                videoSink: videoOutput.videoSink
            }

            Repeater {
                model: cvOverlay.rectangles

                Rectangle {
                    required property rect modelData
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
