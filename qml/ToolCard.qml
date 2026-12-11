pragma ComponentBehavior: Bound
// A tool call as a card: header line, then a body that depends on the tool (`card`), then the
// permission bar while the call waits for the user. Also used for permission requests that have
// no tool row of their own (kind "permission").
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: card

    required property var chat
    required property int index
    required property string rowKind
    required property string toolName
    required property string toolSummary
    required property string toolStatus
    required property string toolDetail
    required property string requestId
    required property string permissionState
    required property string detail
    required property string cardKind
    required property string toolOutput
    required property int outputLines
    required property string inputText
    required property var diff
    required property string diffStats
    required property var todos
    required property string longText
    required property var blocks
    required property var steps
    required property bool expanded
    required property string alwaysLabel

    readonly property int collapsedDiffLines: 12
    readonly property int collapsedChildren: 6
    readonly property bool pending: permissionState === "pending"
    readonly property bool denied: permissionState === "denied"
    readonly property bool isError: toolStatus === "error"
    readonly property bool hasDiff: diff.length > 0
    readonly property bool outputBehindToggle: toolOutput.length > 0 && cardKind !== "todo" && cardKind !== "edit"
                                               && cardKind !== "write"
    readonly property bool expandable: outputBehindToggle || inputText.length > 0
                                       || diff.length > collapsedDiffLines || children.length > collapsedChildren
    property bool denying: false

    function toggle() {
        if (card.expandable)
            card.chat.messages.setExpanded(card.index, !card.expanded)
    }

    implicitHeight: body.implicitHeight + 20
    radius: Theme.radius
    color: Theme.surface
    border.width: 1
    border.color: pending ? Theme.accent : Theme.border

    onPendingChanged: if (!pending) denying = false

    ColumnLayout {
        id: body
        x: 12
        y: 10
        width: parent.width - 24
        spacing: 8

        // Header: status, tool, summary, stats, toggle.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                objectName: "toolStatusGlyph"
                text: {
                    if (card.pending)
                        return "?"
                    switch (card.toolStatus) {
                    case "done": return "✓"
                    case "error": return "✕"
                    case "stopped": return "■"
                    }
                    return "•"
                }
                color: card.pending ? Theme.warning
                     : card.isError ? Theme.danger
                     : card.toolStatus === "done" ? Theme.success : Theme.muted
                font.pixelSize: Theme.smallFontSize + 1
                font.weight: Font.DemiBold
            }
            Label {
                text: card.toolName
                color: Theme.text
                font.family: AppUtil.fixedFont
                font.pixelSize: Theme.codeFontSize
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: card.toolSummary
                elide: Text.ElideRight
                color: Theme.muted
                font.family: AppUtil.fixedFont
                font.pixelSize: Theme.codeFontSize
            }
            Label {
                visible: card.diffStats.length > 0
                text: card.diffStats
                color: Theme.muted
                font.family: AppUtil.fixedFont
                font.pixelSize: Theme.smallFontSize
            }
            Label {
                visible: card.outputBehindToggle && card.outputLines > 0
                text: card.outputLines === 1 ? "1 line" : card.outputLines + " lines"
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize
            }
            Label {
                objectName: "expandToggle"
                visible: card.expandable
                text: card.expanded ? "▾" : "▸"
                color: Theme.muted
                font.pixelSize: Theme.fontSize
            }

            TapHandler { onTapped: card.toggle() }
            HoverHandler { cursorShape: card.expandable ? Qt.PointingHandCursor : Qt.ArrowCursor }
        }

        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: card.toolDetail
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: Theme.smallFontSize
        }

        // Long Bash command, plan, questions.
        Loader {
            Layout.fillWidth: true
            active: card.longText.length > 0 && (card.cardKind !== "plan" || card.blocks !== null)
            visible: active
            sourceComponent: card.cardKind === "plan" ? planText : plainLongText
        }
        Component {
            id: planText
            Column {
                spacing: 8
                Repeater {
                    model: card.blocks
                    delegate: MarkdownBlock {
                        width: parent ? parent.width : 0
                    }
                }
            }
        }
        Component {
            id: plainLongText
            OutputView {
                text: card.longText
                maxHeight: 200
            }
        }

        // Edit / Write: the change.
        DiffView {
            objectName: "diffView"
            Layout.fillWidth: true
            visible: card.hasDiff
            lines: card.diff
            maxLines: card.expanded ? 0 : card.collapsedDiffLines
            showNumbers: card.cardKind === "write"
        }
        Label {
            visible: card.hasDiff && !card.expanded && card.diff.length > card.collapsedDiffLines
            text: "Show all " + card.diff.length + " lines"
            color: Theme.accent
            font.pixelSize: Theme.smallFontSize

            TapHandler { onTapped: card.toggle() }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }

        // TodoWrite: the checklist.
        Column {
            Layout.fillWidth: true
            visible: card.todos.length > 0
            spacing: 4

            Repeater {
                model: card.todos

                delegate: RowLayout {
                    id: todo
                    required property var modelData
                    width: parent ? parent.width : 0
                    spacing: 8

                    Label {
                        Layout.alignment: Qt.AlignTop
                        text: todo.modelData.status === "completed" ? "☑"
                            : todo.modelData.status === "in_progress" ? "◐" : "☐"
                        color: todo.modelData.status === "completed" ? Theme.success
                             : todo.modelData.status === "in_progress" ? Theme.accent : Theme.muted
                        font.pixelSize: Theme.fontSize
                    }
                    Label {
                        Layout.fillWidth: true
                        text: todo.modelData.text
                        wrapMode: Text.Wrap
                        color: todo.modelData.status === "completed" ? Theme.muted : Theme.text
                        font.strikeout: todo.modelData.status === "completed"
                        font.weight: todo.modelData.status === "in_progress" ? Font.DemiBold : Font.Normal
                        font.pixelSize: Theme.fontSize - 1
                    }
                }
            }
        }

        // Subagent: what it did, newest last.
        Column {
            Layout.fillWidth: true
            visible: card.steps.length > 0
            spacing: 3

            Label {
                visible: !card.expanded && card.steps.length > card.collapsedChildren
                text: (card.steps.length - card.collapsedChildren) + " earlier steps"
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize
            }

            Repeater {
                model: card.expanded ? card.steps : card.steps.slice(-card.collapsedChildren)

                delegate: RowLayout {
                    id: child
                    required property var modelData
                    readonly property bool isTool: modelData.kind === "tool"
                    width: parent ? parent.width : 0
                    spacing: 8

                    Rectangle {
                        Layout.fillHeight: true
                        implicitWidth: 2
                        color: Theme.border
                    }
                    Label {
                        Layout.alignment: Qt.AlignTop
                        visible: child.isTool
                        text: child.modelData.status === "done" ? "✓"
                            : child.modelData.status === "error" ? "✕"
                            : child.modelData.status === "stopped" ? "■" : "•"
                        color: child.modelData.status === "error" ? Theme.danger
                             : child.modelData.status === "done" ? Theme.success : Theme.muted
                        font.pixelSize: Theme.smallFontSize
                    }
                    Label {
                        Layout.alignment: Qt.AlignTop
                        visible: child.isTool
                        text: child.isTool ? child.modelData.name : ""
                        color: Theme.text
                        font.family: AppUtil.fixedFont
                        font.pixelSize: Theme.codeFontSize - 1
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        text: child.isTool ? child.modelData.summary : child.modelData.text
                        elide: Text.ElideRight
                        wrapMode: child.isTool ? Text.NoWrap : Text.Wrap
                        maximumLineCount: child.isTool ? 1 : 3
                        color: Theme.muted
                        font.family: child.isTool ? AppUtil.fixedFont : AppUtil.uiFont
                        font.pixelSize: child.isTool ? Theme.codeFontSize - 1 : Theme.smallFontSize + 1
                        font.italic: !child.isTool
                    }
                }
            }
        }

        // Output: behind the toggle, except short errors, which show right away.
        OutputView {
            objectName: "toolOutputView"
            Layout.fillWidth: true
            // Edit/Write success messages add nothing to the diff; their errors do.
            visible: card.toolOutput.length > 0
                     && (card.cardKind === "edit" || card.cardKind === "write" ? card.isError
                         : card.expanded || card.isError || !card.outputBehindToggle)
            text: card.toolOutput
            error: card.isError
            maxHeight: card.expanded ? 320 : 84
        }

        // Generic tools: the raw input.
        Label {
            visible: card.expanded && card.inputText.length > 0
            text: "Input"
            color: Theme.muted
            font.pixelSize: Theme.smallFontSize
        }
        OutputView {
            Layout.fillWidth: true
            visible: card.expanded && card.inputText.length > 0
            text: card.inputText
            maxHeight: 240
        }

        // Permission: the question while pending, the outcome after.
        Rectangle {
            Layout.fillWidth: true
            visible: card.permissionState.length > 0
            implicitHeight: 1
            color: Theme.border
        }
        ColumnLayout {
            objectName: "permissionBar"
            Layout.fillWidth: true
            visible: card.pending
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: card.cardKind === "plan" ? "Approve this plan and start working?"
                    : "Allow " + card.toolName + (card.rowKind === "permission" ? "?" : " to run this?")
                wrapMode: Text.Wrap
                color: Theme.text
                font.pixelSize: Theme.fontSize - 1
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: card.detail
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize + 1
            }

            Flow {
                Layout.fillWidth: true
                visible: !card.denying
                spacing: 8

                FlatButton {
                    objectName: "allowButton"
                    compact: true
                    primary: true
                    text: card.cardKind === "plan" ? "Approve" : "Allow once"
                    onClicked: card.chat.respondPermission(card.requestId, true)
                }
                FlatButton {
                    id: alwaysButton
                    objectName: "alwaysButton"
                    compact: true
                    visible: card.alwaysLabel.length > 0
                    text: "Always allow"
                    onClicked: card.chat.allowAlways(card.requestId)

                    ToolTip.visible: hovered
                    ToolTip.delay: 300
                    ToolTip.text: card.alwaysLabel
                }
                FlatButton {
                    objectName: "denyButton"
                    compact: true
                    text: card.cardKind === "plan" ? "Keep planning" : "Deny"
                    onClicked: {
                        card.denying = true
                        reason.forceActiveFocus()
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                visible: alwaysButton.visible && !card.denying
                // Every part of what "Always allow" does, so nothing happens by surprise.
                text: "Always allow will: " + card.alwaysLabel.split("\n").map(
                          part => part.charAt(0).toLowerCase() + part.slice(1)).join("; ")
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize
            }

            RowLayout {
                Layout.fillWidth: true
                visible: card.denying
                spacing: 8

                TextField {
                    id: reason
                    objectName: "denyReason"
                    Layout.fillWidth: true
                    placeholderText: "Why? Optional; the model sees this."
                    placeholderTextColor: Theme.muted
                    color: Theme.text
                    selectionColor: Theme.selection
                    selectedTextColor: Theme.selectedText
                    font.pixelSize: Theme.fontSize - 2
                    background: Rectangle {
                        implicitHeight: 28
                        radius: 4
                        color: Theme.bg
                        border.width: 1
                        border.color: reason.activeFocus ? Theme.focus : Theme.border
                    }
                    onAccepted: card.chat.deny(card.requestId, reason.text)
                    Keys.onEscapePressed: card.denying = false
                }
                FlatButton {
                    objectName: "confirmDenyButton"
                    compact: true
                    danger: true
                    text: card.cardKind === "plan" ? "Send" : "Deny"
                    onClicked: card.chat.deny(card.requestId, reason.text)
                }
                FlatButton {
                    compact: true
                    text: "Back"
                    onClicked: card.denying = false
                }
            }
        }
        Label {
            objectName: "permissionOutcome"
            visible: card.permissionState.length > 0 && !card.pending
            text: {
                switch (card.permissionState) {
                case "allowed": return card.cardKind === "plan" ? "Plan approved" : "Allowed"
                case "auto": return "Allowed by a rule for this session"
                case "denied": return card.cardKind === "plan" ? "Kept planning" : "Denied"
                case "cancelled": return "Cancelled: no answer needed any more"
                }
                return ""
            }
            color: card.permissionState === "allowed" || card.permissionState === "auto" ? Theme.success
                 : card.denied ? Theme.danger : Theme.muted
            font.pixelSize: Theme.smallFontSize
        }
    }
}
