pragma ComponentBehavior: Bound
// The model and reasoning effort: a small text button under the composer that opens a list.
// Names are lore names (lore/models.json) where there is one; hovering shows the real model ID.
// A model change applies to the next turn. An effort change restarts the agent process (the
// conversation carries on), so it is not offered while a turn runs.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: selector

    required property var chat

    readonly property var models: chat.models
    // The list entry for the chat's model: the chosen alias, else the one resolving to the model ID.
    readonly property var current: {
        const choice = chat.modelChoice.length > 0 ? chat.modelChoice : "default"
        for (let i = 0; i < models.length; ++i) {
            if (models[i].value === choice)
                return models[i]
        }
        for (let j = 0; j < models.length; ++j) {
            if (models[j].resolved === chat.model && models[j].value !== "default")
                return models[j]
        }
        return null
    }
    readonly property var efforts: current ? current.efforts : []
    readonly property bool effortLocked: chat.busy || chat.restarting
    property bool showMore: false

    function choose(value) {
        menu.close()
        selector.chat.setModel(value === "default" ? "" : value)
    }

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight
    visible: models.length > 0 || chat.modelName.length > 0

    Label {
        id: button
        objectName: "modelButton"
        text: (selector.chat.modelName.length > 0 ? selector.chat.modelName : "Default model")
              + (selector.chat.effort.length > 0 ? " · " + selector.chat.effort : "") + "  ▾"
        color: buttonHover.hovered ? Theme.text : Theme.muted
        font.pixelSize: Theme.smallFontSize - 1

        HoverHandler { id: buttonHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: {
                if (menu.opened) {
                    menu.close()
                } else if (selector.models.length > 0) {
                    selector.showMore = selector.current !== null && selector.current.secondary
                    menu.open()
                }
            }
        }
        ToolTip.visible: buttonHover.hovered && selector.chat.model.length > 0
        ToolTip.delay: 600
        ToolTip.text: "Model ID: " + selector.chat.model
    }

    component ModelEntry: Rectangle {
        id: entry

        required property var modelData
        readonly property bool isCurrent: selector.current !== null && selector.current.value === modelData.value

        objectName: "model_" + modelData.value
        width: 312
        implicitHeight: entryText.implicitHeight + 12
        radius: 4
        color: entryHover.hovered ? Theme.rowHover : "transparent"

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
                    text: entry.modelData.name
                    color: Theme.text
                    font.pixelSize: Theme.fontSize - 1
                    font.weight: entry.isCurrent ? Font.DemiBold : Font.Normal
                }
                Label {
                    visible: entry.isCurrent
                    text: "✓"
                    color: Theme.accent
                    font.pixelSize: Theme.fontSize - 1
                }
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: entry.modelData.description
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize
            }
        }

        HoverHandler { id: entryHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: selector.choose(entry.modelData.value) }
        ToolTip.visible: entryHover.hovered
        ToolTip.delay: 900
        ToolTip.text: entry.modelData.resolved + (entry.modelData.backendName !== entry.modelData.name
                                                  ? " (" + entry.modelData.backendName + ")" : "")
    }

    Popup {
        id: menu
        objectName: "modelMenu"
        y: -implicitHeight - 6
        width: 328
        padding: 8
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.border
        }

        contentItem: Column {
            spacing: 2

            Repeater {
                model: selector.models.filter(m => !m.secondary)
                delegate: ModelEntry {}
            }

            Label {
                id: moreToggle
                objectName: "moreModels"
                visible: selector.models.some(m => m.secondary)
                leftPadding: 10
                topPadding: 4
                bottomPadding: 4
                text: (selector.showMore ? "▾ " : "▸ ") + "More models"
                color: moreHover.hovered ? Theme.text : Theme.muted
                font.pixelSize: Theme.smallFontSize

                HoverHandler { id: moreHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: selector.showMore = !selector.showMore }
            }

            Repeater {
                model: selector.showMore ? selector.models.filter(m => m.secondary) : []
                delegate: ModelEntry {}
            }

            Rectangle {
                visible: selector.efforts.length > 0
                width: 312
                height: 1
                color: Theme.border
            }

            ColumnLayout {
                visible: selector.efforts.length > 0
                width: 312
                spacing: 4

                Label {
                    Layout.leftMargin: 10
                    Layout.topMargin: 4
                    text: selector.effortLocked ? "Effort (stop the running turn to change it)" : "Effort"
                    color: Theme.muted
                    font.pixelSize: Theme.smallFontSize
                }

                Flow {
                    Layout.fillWidth: true
                    Layout.leftMargin: 6
                    spacing: 4

                    Repeater {
                        model: [""].concat(selector.efforts)

                        delegate: Rectangle {
                            id: effortButton

                            required property string modelData
                            readonly property bool isCurrent: selector.chat.effort === modelData

                            objectName: "effort_" + (modelData.length > 0 ? modelData : "default")
                            implicitWidth: effortLabel.implicitWidth + 16
                            implicitHeight: 26
                            radius: 4
                            opacity: selector.effortLocked && !isCurrent ? 0.5 : 1
                            color: isCurrent ? Theme.rowCurrent : effortHover.hovered ? Theme.rowHover : "transparent"
                            border.width: 1
                            border.color: isCurrent ? Theme.accent : Theme.border

                            Label {
                                id: effortLabel
                                anchors.centerIn: parent
                                text: effortButton.modelData.length > 0 ? effortButton.modelData : "default"
                                color: Theme.text
                                font.pixelSize: Theme.smallFontSize
                            }

                            HoverHandler {
                                id: effortHover
                                cursorShape: selector.effortLocked ? Qt.ArrowCursor : Qt.PointingHandCursor
                            }
                            TapHandler {
                                enabled: !selector.effortLocked
                                onTapped: selector.chat.setEffort(effortButton.modelData)
                            }
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 10
                    visible: selector.chat.connected && !selector.effortLocked
                    text: "Changing it restarts the agent; the conversation carries on."
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: Theme.smallFontSize - 1
                }
            }
        }
    }
}
