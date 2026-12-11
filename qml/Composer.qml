// Message input. Enter sends, Shift+Enter adds a line, Escape stops a running turn,
// Shift+Tab switches the permission mode. The mode selector sits under the box.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: composer

    required property var chat

    implicitHeight: box.height + Math.max(hint.height, modeSelector.height) + 24
    color: Theme.bg

    function focusInput() { input.forceActiveFocus() }

    function submit() {
        if (composer.chat.busy || input.text.trim().length === 0)
            return
        composer.chat.send(input.text)
        input.clear()
    }

    Rectangle {
        id: box
        x: (parent.width - width) / 2
        y: 8
        width: Math.min(parent.width - 48, Theme.contentWidth)
        height: Math.min(Math.max(input.implicitHeight, 44), 220) + 16
        radius: Theme.radius
        color: Theme.surface
        border.width: 1
        border.color: input.activeFocus ? Theme.accent : Theme.border

        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 8

            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true

                TextArea {
                    id: input
                    objectName: "composerInput"
                    placeholderText: "Write a message"
                    placeholderTextColor: Theme.muted
                    wrapMode: TextEdit.Wrap
                    color: Theme.text
                    selectionColor: Theme.selection
                    selectedTextColor: Theme.text
                    font.pixelSize: Theme.fontSize
                    background: null
                    leftPadding: 6
                    rightPadding: 6

                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            if (event.modifiers & Qt.ShiftModifier)
                                return
                            event.accepted = true
                            composer.submit()
                        } else if (event.key === Qt.Key_Backtab) {
                            event.accepted = true
                            modeSelector.cycle()
                        } else if (event.key === Qt.Key_Escape && composer.chat.busy) {
                            event.accepted = true
                            composer.chat.stop()
                        }
                    }
                }
            }

            FlatButton {
                objectName: "sendButton"
                Layout.alignment: Qt.AlignBottom
                primary: !composer.chat.busy
                enabled: composer.chat.busy ? !composer.chat.stopping : input.text.trim().length > 0
                text: composer.chat.stopping ? "Stopping…" : composer.chat.busy ? "Stop" : "Send"
                onClicked: composer.chat.busy ? composer.chat.stop() : composer.submit()
            }
        }
    }

    ModeSelector {
        id: modeSelector
        x: box.x + 2
        anchors.top: box.bottom
        anchors.topMargin: 6
        chat: composer.chat
    }

    Label {
        id: hint
        x: box.x + box.width - width - 2
        anchors.top: box.bottom
        anchors.topMargin: 6
        text: composer.chat.pendingPermissions > 0 ? "Waiting for your answer above"
            : composer.chat.busy ? "Esc to stop" : "Enter to send · Shift+Enter new line · Shift+Tab mode"
        color: Theme.muted
        font.pixelSize: Theme.smallFontSize - 1
    }
}
