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

    ScrollBar.vertical: ScrollBar {
        id: vbar
        // Grabbing the bar is the user taking over; letting go at the bottom hands it back.
        onPressedChanged: view.follow = pressed ? false : view.nearEnd()
    }

    // Own wheel handling: a fixed step per notch, touchpads scroll by their pixels, and any
    // upward scroll stops following at once (the Flickable default moved ~12 px a notch,
    // so streaming output kept pulling the view back before it left the follow zone).
    readonly property real wheelStep: 90

    function scrollBy(dy) {
        const top = originY - topMargin
        const y = Math.max(top, Math.min(contentY + dy, Math.max(top, endY)))
        if (dy < 0)
            follow = false
        contentY = y
        if (dy > 0 && nearEnd())
            follow = true
    }

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        orientation: Qt.Vertical
        onWheel: event => {
            const dy = event.pixelDelta.y !== 0 ? -event.pixelDelta.y
                                                : -event.angleDelta.y / 120 * view.wheelStep
            view.scrollBy(dy)
            event.accepted = true
        }
    }

    delegate: MessageRow {
        width: view.width
        chat: view.chat
    }

    readonly property real endY: originY + contentHeight + bottomMargin - height

    function nearEnd() { return contentY >= endY - 40 }

    function scrollToEnd() {
        if (!follow)
            return
        autoScrolling = true
        positionViewAtEnd()
        // positionViewAtEnd() leaves out bottomMargin; go all the way down.
        if (contentHeight + topMargin + bottomMargin > height)
            contentY = endY
        autoScrolling = false
    }

    // Switching chats starts at the newest message.
    onChatChanged: {
        follow = true
        Qt.callLater(scrollToEnd)
    }
    onContentHeightChanged: if (follow) Qt.callLater(scrollToEnd)
    onCountChanged: if (follow) Qt.callLater(scrollToEnd)
    property real lastY: 0
    onContentYChanged: {
        // Dragging or flicking upwards is the user reading back: stop following.
        if (!autoScrolling && (moving || dragging || vbar.pressed))
            follow = contentY < lastY - 0.5 ? false : nearEnd()
        lastY = contentY
    }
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
            text: view.chat.loading ? "Loading the conversation…" : "The channel is open. Send a message to begin."
            color: Theme.muted
            font.pixelSize: Theme.fontSize
        }
    }
}
