pragma ComponentBehavior: Bound
// The message list. Sticks to the bottom while streaming unless the user scrolls up.
import QtQuick
import QtQuick.Controls

ListView {
    id: view
    objectName: "chatView"

    required property var chat
    property bool follow: true
    property bool autoScrolling: false

    clip: true
    spacing: 14
    topMargin: 24
    bottomMargin: 24
    model: chat.messages
    boundsBehavior: Flickable.StopAtBounds

    ScrollBar.vertical: ScrollBar {}

    delegate: MessageRow {
        width: view.width
        chat: view.chat
    }

    readonly property real endY: originY + contentHeight + bottomMargin - height

    function nearEnd() { return contentY >= endY - 40 }

    function scrollToEnd() {
        autoScrolling = true
        positionViewAtEnd()
        // positionViewAtEnd() leaves out bottomMargin; go all the way down.
        if (contentHeight + topMargin + bottomMargin > height)
            contentY = endY
        autoScrolling = false
    }

    onContentHeightChanged: if (follow) Qt.callLater(scrollToEnd)
    onCountChanged: if (follow) Qt.callLater(scrollToEnd)
    onContentYChanged: if (!autoScrolling && (moving || dragging)) follow = nearEnd()
    onMovementEnded: follow = nearEnd()

    Connections {
        target: view.chat
        // A new message from the user always jumps to the bottom.
        function onBusyChanged() {
            if (view.chat.busy) {
                view.follow = true
                Qt.callLater(view.scrollToEnd)
            }
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 8
        visible: view.count === 0

        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Canalis"
            color: Theme.text
            font.pixelSize: 28
            font.weight: Font.Light
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "The channel is open. Send a message to begin."
            color: Theme.muted
            font.pixelSize: Theme.fontSize
        }
    }
}
