pragma ComponentBehavior: Bound

import QtQuick

import QGroundControl
import QGroundControl.Controls

Item {
    id: root
    required property CvManualEditor editor
    required property bool drawingEnabled
    readonly property rect area: editor.visibleVideo
    readonly property real handleSize: ScreenTools.defaultFontPixelHeight * 0.65
    readonly property real touchRadius: ScreenTools.defaultFontPixelHeight * 1.25
    x: area.x
    y: area.y
    width: area.width
    height: area.height
    clip: true

    Rectangle {
        id: outline
        readonly property rect box: root.editor.displayBox
        x: box.x - root.x
        y: box.y - root.y
        width: box.width
        height: box.height
        visible: width > 0 && height > 0
        color: "#2030e8ff"
        border.color: "#30e8ff"
        border.width: 2

        Repeater {
            model: root.drawingEnabled ? 4 : 0
            Rectangle {
                required property int index
                x: (index % 2 ? outline.width : 0) - width / 2
                y: (index >= 2 ? outline.height : 0) - height / 2
                width: root.handleSize
                height: width
                radius: width / 2
                color: "white"
                border.color: "#185661"
            }
        }
    }

    MultiPointTouchArea {
        id: input
        objectName: "cvRegionInput"
        anchors.fill: parent
        enabled: root.drawingEnabled
        minimumTouchPoints: 1
        maximumTouchPoints: 1
        mouseEnabled: true

        function position(sample: TouchPoint): point {
            return Qt.point(root.x + sample.x, root.y + sample.y)
        }

        onPressed: (points) => root.editor.beginDrag(input.position(points[0]), root.touchRadius)
        onUpdated: (points) => root.editor.drag(input.position(points[0]))
        onReleased: (points) => {
            root.editor.drag(input.position(points[0]))
            root.editor.endDrag()
        }
        onCanceled: root.editor.cancelDrag()
    }
}
