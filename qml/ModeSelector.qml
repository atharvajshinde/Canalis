pragma ComponentBehavior: Bound
// The permission mode: a small text button under the composer that opens a list of modes.
// Bypass asks for confirmation first, and the first time restarts the session to allow it.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: selector

    required property var chat

    readonly property var modes: [
        { mode: "default", label: "Ask first", help: "Ask before edits and commands." },
        { mode: "acceptEdits", label: "Accept edits", help: "Edit files without asking. Still ask before commands." },
        { mode: "plan", label: "Plan only", help: "Read and plan. Change nothing until you approve the plan." },
        { mode: "auto", label: "Auto", help: "Run what the CLI judges safe. Ask about the rest." },
        { mode: "dontAsk", label: "Don't ask", help: "Never ask. Deny anything not already allowed." },
        { mode: "bypassPermissions", label: "Bypass", help: "Run every tool without asking. Sandboxes only." }
    ]
    readonly property bool bypass: chat.permissionMode === "bypassPermissions"

    function labelFor(mode) {
        for (let i = 0; i < modes.length; ++i) {
            if (modes[i].mode === mode)
                return modes[i].label
        }
        return mode
    }

    function choose(mode) {
        menu.close()
        if (mode === "bypassPermissions" && !selector.bypass)
            confirm.open()
        else
            selector.chat.setPermissionMode(mode)
    }

    // Shift+Tab in the composer: the three everyday modes in turn, like the CLI.
    function cycle() {
        const order = ["default", "acceptEdits", "plan"]
        const at = order.indexOf(selector.chat.permissionMode)
        selector.chat.setPermissionMode(order[(at + 1) % order.length])
    }

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight

    Label {
        id: button
        objectName: "modeButton"
        text: (selector.chat.restarting ? "Restarting…" : "Mode: " + selector.labelFor(selector.chat.permissionMode))
              + "  ▾"
        color: selector.bypass ? Theme.danger : buttonHover.hovered ? Theme.text : Theme.muted
        font.pixelSize: Theme.smallFontSize - 1
        font.weight: selector.bypass ? Font.DemiBold : Font.Normal

        HoverHandler { id: buttonHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: menu.opened ? menu.close() : menu.open() }
    }

    Popup {
        id: menu
        objectName: "modeMenu"
        y: -implicitHeight - 6
        width: 340
        padding: 4
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.border
        }

        contentItem: Column {
            spacing: 0

            Repeater {
                model: selector.modes

                delegate: Rectangle {
                    id: entry

                    required property var modelData
                    readonly property bool current: selector.chat.permissionMode === modelData.mode
                    readonly property bool available: !selector.chat.restarting
                                                      && !(modelData.mode === "bypassPermissions" && selector.chat.busy && !selector.bypass)

                    objectName: "mode_" + modelData.mode
                    width: 332
                    implicitHeight: entryText.implicitHeight + 12
                    radius: 4
                    color: entryHover.hovered && available ? Theme.codeBg : "transparent"
                    opacity: available ? 1 : 0.5

                    ColumnLayout {
                        id: entryText
                        x: 10
                        y: 6
                        width: parent.width - 20
                        spacing: 1

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: entry.modelData.label
                                color: entry.modelData.mode === "bypassPermissions" ? Theme.danger : Theme.text
                                font.pixelSize: Theme.fontSize - 1
                                font.weight: entry.current ? Font.DemiBold : Font.Normal
                            }
                            Label {
                                visible: entry.current
                                text: "✓"
                                color: Theme.accent
                                font.pixelSize: Theme.fontSize - 1
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: entry.modelData.mode === "bypassPermissions" && selector.chat.busy && !selector.bypass
                                  ? "Stop the running turn first." : entry.modelData.help
                            wrapMode: Text.Wrap
                            color: Theme.muted
                            font.pixelSize: Theme.smallFontSize
                        }
                    }

                    HoverHandler { id: entryHover; cursorShape: entry.available ? Qt.PointingHandCursor : Qt.ArrowCursor }
                    TapHandler {
                        enabled: entry.available
                        onTapped: selector.choose(entry.modelData.mode)
                    }
                }
            }
        }
    }

    Popup {
        id: confirm
        objectName: "bypassConfirm"
        parent: Overlay.overlay
        x: parent ? (parent.width - width) / 2 : 0
        y: parent ? (parent.height - height) / 2 : 0
        width: 420
        modal: true
        focus: true
        padding: 20
        closePolicy: Popup.CloseOnEscape

        Overlay.modal: Rectangle { color: Theme.dark ? "#99000000" : "#66000000" }

        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.danger
        }

        contentItem: ColumnLayout {
            spacing: 12

            Label {
                Layout.fillWidth: true
                text: "Turn on bypass mode?"
                color: Theme.text
                font.pixelSize: Theme.fontSize + 1
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: "The agent will run any command and change any file without asking, including "
                      + "deleting files and using the network. Use it only in a sandbox or a folder you can restore."
                wrapMode: Text.Wrap
                color: Theme.text
                font.pixelSize: Theme.fontSize - 1
            }
            Label {
                Layout.fillWidth: true
                visible: selector.chat.connected
                text: "The session restarts once to allow this. The conversation carries on."
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize + 1
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8

                FlatButton {
                    objectName: "bypassCancel"
                    text: "Cancel"
                    onClicked: confirm.close()
                }
                FlatButton {
                    objectName: "bypassConfirmButton"
                    danger: true
                    text: "Turn on bypass"
                    onClicked: {
                        confirm.close()
                        selector.chat.setPermissionMode("bypassPermissions")
                    }
                }
            }
        }
    }
}
