// A fenced code block: language label, Copy, and highlighted code that scrolls sideways.
import QtQuick
import QtQuick.Controls

Rectangle {
    id: codeBlock

    property string html
    property string code
    property string language

    implicitHeight: header.height + body.height
    radius: Theme.radius
    color: Theme.codeBg
    border.width: 1
    border.color: Theme.border

    Item {
        id: header
        width: parent.width
        height: 30

        Label {
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: codeBlock.language.length > 0 ? codeBlock.language : "text"
            color: Theme.muted
            font.pixelSize: Theme.smallFontSize
        }

        Label {
            id: copyLabel
            objectName: "copyButton"
            property bool copied: false
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: copied ? "Copied" : "Copy"
            color: copyHover.hovered ? Theme.text : Theme.muted
            font.pixelSize: Theme.smallFontSize

            HoverHandler {
                id: copyHover
                cursorShape: Qt.PointingHandCursor
            }
            TapHandler {
                onTapped: {
                    AppUtil.copy(codeBlock.code)
                    copyLabel.copied = true
                    copiedTimer.restart()
                }
            }
            Timer {
                id: copiedTimer
                interval: 1500
                onTriggered: copyLabel.copied = false
            }
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }
    }

    Flickable {
        id: body
        y: header.height
        width: parent.width
        height: codeText.implicitHeight + (hbar.visible ? hbar.height : 0)
        contentWidth: codeText.implicitWidth
        contentHeight: codeText.implicitHeight
        clip: true
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentWidth > width

        ScrollBar.horizontal: ScrollBar {
            id: hbar
            visible: body.contentWidth > body.width
        }

        TextEdit {
            id: codeText
            padding: 12
            text: codeBlock.html
            textFormat: TextEdit.RichText
            wrapMode: TextEdit.NoWrap
            readOnly: true
            selectByMouse: true
            color: Theme.text
            selectionColor: Theme.selection
            selectedTextColor: Theme.selectedText
            font.family: AppUtil.fixedFont
            font.pixelSize: Theme.codeFontSize
        }
    }
}
