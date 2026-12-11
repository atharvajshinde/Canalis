// One attached file: a picture's thumbnail or the file type, its name and size.
// In the composer it has a remove button; in a sent message it does not.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: chip

    // {name, kind: "image"|"pdf"|"text", size, thumbnail}
    required property var attachment
    property bool removable: false
    signal removeClicked()

    readonly property bool hasThumbnail: attachment.thumbnail && attachment.thumbnail.length > 0

    objectName: "attachmentChip"
    implicitWidth: Math.min(row.implicitWidth + 12, 260)
    implicitHeight: 44
    radius: Theme.radius
    color: Theme.codeBg
    border.width: 1
    border.color: Theme.border

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: 4
        anchors.rightMargin: chip.removable ? 2 : 8
        spacing: 8

        Rectangle {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            radius: 4
            color: Theme.surface
            clip: true

            Image {
                anchors.fill: parent
                visible: chip.hasThumbnail
                source: chip.hasThumbnail ? chip.attachment.thumbnail : ""
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
            }
            Label {
                anchors.centerIn: parent
                visible: !chip.hasThumbnail
                text: chip.attachment.kind === "pdf" ? "PDF" : chip.attachment.kind === "image" ? "IMG" : "TXT"
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize - 2
                font.weight: Font.DemiBold
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            Label {
                Layout.fillWidth: true
                Layout.maximumWidth: 170
                text: chip.attachment.name
                elide: Text.ElideMiddle
                color: Theme.text
                font.pixelSize: Theme.smallFontSize
            }
            Label {
                visible: text.length > 0
                text: chip.attachment.size
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize - 1
            }
        }

        ToolButton {
            id: remove
            objectName: "removeAttachment"
            visible: chip.removable
            implicitWidth: 24
            implicitHeight: 24
            padding: 0
            contentItem: Label {
                text: "×"
                color: remove.hovered ? Theme.text : Theme.muted
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: Theme.fontSize
            }
            background: Rectangle {
                radius: 4
                color: remove.hovered ? Theme.rowHover : "transparent"
            }
            onClicked: chip.removeClicked()
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: "Remove"
        }
    }
}
