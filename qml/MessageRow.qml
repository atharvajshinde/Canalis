pragma ComponentBehavior: Bound
// One row of the chat. Picks a component by `kind`.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: row

    required property int index
    required property string kind
    required property string text
    required property var blocks
    required property bool streaming
    required property string toolName
    required property string toolSummary
    required property string toolStatus
    required property string toolDetail
    required property string requestId
    required property string permissionState
    required property string detail
    required property string card
    required property string toolOutput
    required property int outputLines
    required property string inputText
    required property var diff
    required property string diffStats
    required property var todos
    required property string longText
    required property var steps
    required property bool expanded
    required property string alwaysLabel
    required property var attachments

    property var chat: null
    readonly property int columnWidth: Math.min(width - 48, Theme.contentWidth)

    implicitHeight: loader.height

    Loader {
        id: loader
        x: (row.width - width) / 2
        width: row.columnWidth
        sourceComponent: {
            switch (row.kind) {
            case "user": return userComponent
            case "assistant": return assistantComponent
            case "thinking": return thinkingComponent
            case "tool":
            case "permission": return toolComponent
            case "error": return errorComponent
            case "turnInfo": return turnInfoComponent
            }
            return null
        }
    }

    Component {
        id: userComponent

        Item {
            implicitHeight: (files.visible ? files.height + 6 : 0) + (bubble.visible ? bubble.height : 0)

            // What was attached, right-aligned above the text.
            Flow {
                id: files
                objectName: "sentAttachments"
                anchors.right: parent.right
                width: parent.width * 0.8
                visible: row.attachments && row.attachments.length > 0
                layoutDirection: Qt.RightToLeft
                spacing: 6

                Repeater {
                    // Right to left reverses the order; reverse it back.
                    model: row.attachments ? row.attachments.slice().reverse() : []
                    delegate: AttachmentChip {
                        required property var modelData
                        attachment: modelData
                    }
                }
            }

            Rectangle {
                id: bubble
                anchors.right: parent.right
                y: files.visible ? files.height + 6 : 0
                visible: row.text.length > 0
                width: Math.min(parent.width * 0.8, userText.implicitWidth + 28)
                height: userText.implicitHeight + 20
                radius: Theme.radius
                color: Theme.userBubble

                TextEdit {
                    id: userText
                    x: 14
                    y: 10
                    width: parent.width - 28
                    text: row.text
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    readOnly: true
                    selectByMouse: true
                    color: Theme.text
                    selectionColor: Theme.selection
                    selectedTextColor: Theme.selectedText
                    font.pixelSize: Theme.fontSize
                }
            }
        }
    }

    Component {
        id: assistantComponent

        Column {
            spacing: 10

            Repeater {
                model: row.blocks
                delegate: MarkdownBlock {
                    width: parent ? parent.width : 0
                }
            }
        }
    }

    Component {
        id: thinkingComponent

        Column {
            id: thinking
            property bool expanded: false
            spacing: 6

            Label {
                text: (thinking.expanded ? "▾ " : "▸ ") + (row.streaming ? "Thinking…" : "Thinking")
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize + 1

                TapHandler { onTapped: thinking.expanded = !thinking.expanded }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }

            TextEdit {
                visible: thinking.expanded
                width: parent.width
                leftPadding: 12
                text: row.text
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                color: Theme.muted
                selectionColor: Theme.selection
                selectedTextColor: Theme.selectedText
                font.pixelSize: Theme.smallFontSize + 1
                font.italic: true
            }
        }
    }

    Component {
        id: toolComponent

        ToolCard {
            chat: row.chat
            index: row.index
            rowKind: row.kind
            toolName: row.toolName
            toolSummary: row.toolSummary
            toolStatus: row.toolStatus
            toolDetail: row.toolDetail
            requestId: row.requestId
            permissionState: row.permissionState
            detail: row.detail
            cardKind: row.card
            toolOutput: row.toolOutput
            outputLines: row.outputLines
            inputText: row.inputText
            diff: row.diff
            diffStats: row.diffStats
            todos: row.todos
            longText: row.longText
            blocks: row.blocks
            steps: row.steps
            expanded: row.expanded
            alwaysLabel: row.alwaysLabel
        }
    }

    Component {
        id: errorComponent

        Item {
            implicitHeight: errorText.implicitHeight

            Rectangle {
                width: 3
                height: parent.height
                color: Theme.danger
            }
            TextEdit {
                id: errorText
                x: 12
                width: parent.width - 12
                text: row.text
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                color: Theme.danger
                selectionColor: Theme.selection
                selectedTextColor: Theme.selectedText
                font.pixelSize: Theme.fontSize - 1
            }
        }
    }

    Component {
        id: turnInfoComponent

        Label {
            text: row.text.length > 0 ? row.text + (row.detail.length > 0 ? " · " + row.detail : "")
                                      : row.detail
            color: Theme.muted
            font.pixelSize: Theme.smallFontSize

            HoverHandler { id: infoHover }
            ToolTip.visible: infoHover.hovered && row.detail.indexOf("$") >= 0
            ToolTip.text: "Cost is the list price the CLI reports. A subscription is not billed per turn."
        }
    }
}
