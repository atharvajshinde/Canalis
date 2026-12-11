pragma ComponentBehavior: Bound
// Message input. Enter sends, Shift+Enter adds a line, Escape stops a running turn,
// Shift+Tab switches the permission mode. "/" at the start lists slash commands.
// Files: the + button, Ctrl+V with a picture on the clipboard, or drop them on the window.
// The mode and model selectors sit under the box.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Rectangle {
    id: composer

    required property var chat
    // Something went wrong that the user should read (a file that can't be attached).
    signal problem(string message)

    implicitHeight: box.height + Math.max(hint.height, modeSelector.height) + 24
    color: Theme.bg

    function focusInput() { input.forceActiveFocus() }

    // Add files (URLs from a dialog or a drop). Reports the first problem.
    function attachUrls(urls) {
        for (let i = 0; i < urls.length; ++i) {
            const error = composer.chat.attach(urls[i])
            if (error.length > 0) {
                composer.problem(error)
                return
            }
        }
        composer.focusInput()
    }

    // Each chat keeps its own unsent text.
    property var boundChat: null
    onChatChanged: {
        if (boundChat)
            boundChat.draft = input.text
        input.text = chat ? chat.draft : ""
        boundChat = chat
    }
    Component.onCompleted: boundChat = chat

    readonly property bool canSend: input.text.trim().length > 0 || composer.chat.attachments.length > 0

    function submit() {
        if (composer.chat.busy || !composer.canSend)
            return
        composer.chat.send(input.text)
        input.clear()
    }

    // Slash commands: the text so far is "/word" (no space yet).
    readonly property var slashQuery: {
        const t = input.text
        if (t.length === 0 || t[0] !== "/" || /\s/.test(t))
            return null
        return t.substring(1).toLowerCase()
    }
    readonly property var slashMatches: {
        if (slashQuery === null)
            return []
        const all = composer.chat.commands
        const starts = []
        const contains = []
        for (let i = 0; i < all.length; ++i) {
            const name = all[i].name.toLowerCase()
            if (name.startsWith(slashQuery))
                starts.push(all[i])
            else if (slashQuery.length > 0 && name.indexOf(slashQuery) >= 0)
                contains.push(all[i])
        }
        return starts.concat(contains).slice(0, 60)
    }
    property int slashIndex: 0
    property bool slashDismissed: false
    readonly property bool slashOpen: slashMatches.length > 0 && !slashDismissed && input.activeFocus
    onSlashQueryChanged: {
        slashIndex = 0
        if (slashQuery === null)
            slashDismissed = false
    }

    function completeSlash(index) {
        const cmd = composer.slashMatches[index]
        if (!cmd)
            return
        // The space ends the command word, which closes the list.
        input.text = "/" + cmd.name + " "
        input.cursorPosition = input.text.length
    }

    Rectangle {
        id: box
        x: (parent.width - width) / 2
        y: 8
        width: Math.min(parent.width - 48, Theme.contentWidth)
        height: boxColumn.implicitHeight + 16
        radius: Theme.radius
        color: Theme.surface
        border.width: 1
        border.color: input.activeFocus ? Theme.focus : Theme.border

        ColumnLayout {
            id: boxColumn
            anchors.fill: parent
            anchors.margins: 8
            spacing: 6

            // Files waiting to go with the message.
            Flow {
                objectName: "attachmentStrip"
                Layout.fillWidth: true
                visible: composer.chat.attachments.length > 0
                spacing: 6

                Repeater {
                    model: composer.chat.attachments

                    delegate: AttachmentChip {
                        required property var modelData
                        required property int index
                        attachment: modelData
                        removable: true
                        onRemoveClicked: composer.chat.removeAttachment(index)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 4

                ToolButton {
                    id: attachButton
                    objectName: "attachButton"
                    Layout.alignment: Qt.AlignBottom
                    Layout.bottomMargin: 4
                    implicitWidth: 32
                    implicitHeight: 32
                    padding: 0
                    contentItem: Label {
                        text: "+"
                        color: attachButton.hovered ? Theme.text : Theme.muted
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        font.pixelSize: Theme.fontSize + 5
                    }
                    background: Rectangle {
                        radius: Theme.radius
                        color: attachButton.hovered ? Theme.rowHover : "transparent"
                    }
                    onClicked: fileDialog.open()
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: "Attach files: pictures, PDFs, text (or paste, or drop them here)"
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(Math.max(input.implicitHeight, 44), 220)

                    TextArea {
                        id: input
                        objectName: "composerInput"
                        placeholderText: "Write a message, / for commands"
                        placeholderTextColor: Theme.muted
                        wrapMode: TextEdit.Wrap
                        color: Theme.text
                        selectionColor: Theme.selection
                        selectedTextColor: Theme.selectedText
                        font.pixelSize: Theme.fontSize
                        background: null
                        leftPadding: 6
                        rightPadding: 6

                        Keys.onPressed: event => {
                            if (composer.slashOpen) {
                                if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                                    event.accepted = true
                                    const n = composer.slashMatches.length
                                    composer.slashIndex = (composer.slashIndex + (event.key === Qt.Key_Down ? 1 : n - 1)) % n
                                    return
                                }
                                if (event.key === Qt.Key_Tab
                                        || ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                            && !(event.modifiers & Qt.ShiftModifier))) {
                                    event.accepted = true
                                    composer.completeSlash(composer.slashIndex)
                                    return
                                }
                                if (event.key === Qt.Key_Escape) {
                                    event.accepted = true
                                    composer.slashDismissed = true
                                    return
                                }
                            }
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
                            } else if (event.matches(StandardKey.Paste) && AppUtil.clipboardHasImage()) {
                                event.accepted = true
                                const error = AppUtil.pasteImage(composer.chat)
                                if (error.length > 0)
                                    composer.problem(error)
                            }
                        }
                    }
                }

                FlatButton {
                    objectName: "sendButton"
                    Layout.alignment: Qt.AlignBottom
                    Layout.bottomMargin: 4
                    primary: !composer.chat.busy
                    enabled: composer.chat.busy ? !composer.chat.stopping : composer.canSend
                    text: composer.chat.stopping ? "Stopping…" : composer.chat.busy ? "Stop" : "Send"
                    onClicked: composer.chat.busy ? composer.chat.stop() : composer.submit()
                }
            }
        }
    }

    // Slash command list, above the box.
    Popup {
        id: slashPopup
        objectName: "slashPopup"
        visible: composer.slashOpen
        x: box.x
        y: box.y - height - 6
        width: box.width
        height: Math.min(slashList.contentHeight, 280) + 8
        padding: 4
        closePolicy: Popup.NoAutoClose

        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.border
        }

        contentItem: ListView {
            id: slashList
            objectName: "slashList"
            clip: true
            model: composer.slashMatches
            currentIndex: composer.slashIndex
            boundsBehavior: Flickable.StopAtBounds
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            ScrollBar.vertical: ScrollBar { policy: slashList.contentHeight > slashList.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

            delegate: Rectangle {
                id: cmdRow
                required property var modelData
                required property int index
                width: slashList.width
                implicitHeight: 30
                radius: 4
                color: index === composer.slashIndex ? Theme.rowCurrent : cmdHover.hovered ? Theme.rowHover : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 10

                    Label {
                        text: "/" + cmdRow.modelData.name
                        color: Theme.text
                        font.family: AppUtil.fixedFont
                        font.pixelSize: Theme.fontSize - 2
                    }
                    Label {
                        visible: cmdRow.modelData.hint.length > 0
                        text: cmdRow.modelData.hint
                        color: Theme.muted
                        font.family: AppUtil.fixedFont
                        font.pixelSize: Theme.smallFontSize
                    }
                    Label {
                        Layout.fillWidth: true
                        text: cmdRow.modelData.description
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize
                    }
                }

                HoverHandler { id: cmdHover; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    onTapped: {
                        composer.completeSlash(cmdRow.index)
                        composer.focusInput()
                    }
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: "Attach files"
        fileMode: FileDialog.OpenFiles
        nameFilters: ["Pictures, PDFs and text (*)", "Pictures (*.png *.jpg *.jpeg *.gif *.webp *.heic *.avif)",
                      "PDF documents (*.pdf)"]
        onAccepted: composer.attachUrls(selectedFiles)
    }

    ModeSelector {
        id: modeSelector
        x: box.x + 2
        anchors.top: box.bottom
        anchors.topMargin: 6
        chat: composer.chat
    }

    ModelSelector {
        id: modelSelector
        x: modeSelector.x + modeSelector.width + 16
        anchors.top: box.bottom
        anchors.topMargin: 6
        chat: composer.chat
    }

    Label {
        id: hint
        x: box.x + box.width - width - 2
        anchors.top: box.bottom
        anchors.topMargin: 6
        // Hidden when the window is too narrow for it next to the selectors.
        visible: x > modelSelector.x + modelSelector.width + 12
        text: composer.chat.pendingPermissions > 0 ? "Waiting for your answer above"
            : composer.chat.busy ? "Esc to stop" : "Enter to send · Shift+Enter new line · Shift+Tab mode"
        color: Theme.muted
        font.pixelSize: Theme.smallFontSize - 1
    }
}
