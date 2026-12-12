pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import QGroundControl
import QGroundControl.Controls

QGCButton {
    id: root
    objectName: "cvClassSelector"

    required property CvOperatorController controller
    readonly property list<string> availableGroups: Object.keys(_labels)
    readonly property list<string> appliedSelection: controller ? controller.detectionGroups : []
    readonly property bool applying: !!controller && controller.applyingDetectionGroups

    readonly property var _labels: ({
        PERSON: qsTr("Person"),
        CAR: qsTr("Car"),
        TRUCK: qsTr("Truck"),
        BUILDING: qsTr("Building"),
        AIRPLANE: qsTr("Airplane"),
        TRAIN: qsTr("Train"),
        MOTORCYCLE: qsTr("Motorcycle"),
        HELICOPTER: qsTr("Helicopter"),
        TANK: qsTr("Tank"),
        BOAT: qsTr("Boat"),
        SHIP: qsTr("Ship")
    })

    readonly property string _summary: !controller || !controller.online ? qsTr("Offline")
        : !appliedSelection.length ? qsTr("Unavailable")
        : appliedSelection.length === availableGroups.length ? qsTr("All")
        : appliedSelection.length === 1 ? _labels[appliedSelection[0]]
        : qsTr("%1 selected").arg(appliedSelection.length)
    text: (applying ? qsTr("Classes: %1 …") : qsTr("Classes: %1")).arg(_summary)
    leftPadding: ScreenTools.defaultFontPixelWidth
    rightPadding: 3 * leftPadding
    heightFactor: 0.3

    QGCColoredImage {
        anchors.right: parent.right
        anchors.rightMargin: root.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        width: root.leftPadding
        height: width
        source: "/qmlimages/arrow-down.png"
        color: root.textColor
    }

    onClicked: panel.open()
    onVisibleChanged: if (!visible) panel.close()

    Connections {
        target: root.controller
        function onDetectionGroupsChanged() {
            if (panel.visible)
                panel.draft = root.controller.detectionGroups
        }
        function onDetectionGroupsError(message) {
            QGroundControl.showMessageDialog(root, qsTr("Detection classes"), message)
        }
    }

    QGCPalette { id: panelPalette; colorGroupEnabled: true }

    Popup {
        id: panel
        objectName: "cvClassPanel"
        property list<string> draft

        // Keep the summary visible when there is too little space below it.
        readonly property bool beside: root.mapToItem(null, 0, root.height).y + height + margins > root.Window.height
        x: beside ? root.width + margins : 0
        y: beside ? 0 : root.height
        margins: ScreenTools.defaultFontPixelWidth
        padding: margins
        width: Math.min(root.Window.width - 2 * margins, ScreenTools.defaultFontPixelWidth * 22)
        height: Math.min(root.Window.height - 2 * margins, choices.height + applyButton.height + 3 * padding)
        modal: true
        dim: false
        focus: true
        onAboutToShow: {
            draft = root.appliedSelection
            scroll.contentY = 0
        }
        onClosed: draft = root.appliedSelection

        background: Rectangle {
            color: panelPalette.window
            radius: ScreenTools.defaultBorderRadius
            border.color: panelPalette.text
        }

        QGCFlickable {
            id: scroll
            anchors.fill: parent
            anchors.bottomMargin: applyButton.height + panel.padding
            indicatorColor: panelPalette.text
            contentHeight: choices.height
            clip: true
            flickableDirection: Flickable.VerticalFlick

            Column {
                id: choices
                width: scroll.width

                QGCCheckBox {
                    objectName: "cvAll"
                    width: parent.width
                    text: qsTr("All")
                    checked: panel.draft.length === root.availableGroups.length
                    onClicked: panel.draft = checked ? root.availableGroups : []
                }

                Repeater {
                    model: root.availableGroups
                    delegate: QGCCheckBox {
                        required property string modelData
                        objectName: "cvGroup" + modelData
                        width: choices.width
                        text: root._labels[modelData]
                        checked: panel.draft.includes(modelData)
                        onClicked: panel.draft = root.availableGroups.filter(group =>
                            group === modelData ? checked : panel.draft.includes(group))
                    }
                }
            }
        }

        QGCButton {
            id: applyButton
            objectName: "cvApply"
            anchors.bottom: parent.bottom
            width: parent.width
            text: root.applying ? qsTr("Applying…") : qsTr("Apply")
            enabled: !!root.controller && root.controller.remoteControlAllowed && !root.controller.waiting &&
                     root.appliedSelection.length > 0 && panel.draft.length > 0 &&
                     panel.draft.join() !== root.appliedSelection.join()
            onClicked: {
                if (root.controller.setDetectionGroups(panel.draft))
                    panel.close()
            }
        }
    }
}
