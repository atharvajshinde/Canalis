pragma ComponentBehavior: Bound
// One markdown block of an assistant message (see MarkdownBlockModel roles).
import QtQuick

Item {
    id: block

    required property string blockType
    required property string html
    required property int level
    required property string language
    required property string code

    implicitHeight: loader.height

    Loader {
        id: loader
        width: block.width
        sourceComponent: {
            switch (block.blockType) {
            case "code": return codeComponent
            case "quote": return quoteComponent
            case "rule": return ruleComponent
            }
            return textComponent
        }
    }

    component RichText: TextEdit {
        textFormat: TextEdit.RichText
        wrapMode: TextEdit.Wrap
        readOnly: true
        selectByMouse: true
        color: Theme.text
        selectionColor: Theme.selection
        selectedTextColor: Theme.selectedText
        font.pixelSize: Theme.fontSize
        onLinkActivated: link => AppUtil.openLink(link)

        HoverHandler {
            cursorShape: parent.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.IBeamCursor
        }
    }

    Component {
        id: textComponent

        RichText {
            text: block.html
            topPadding: block.blockType === "heading" ? 6 : 0
            font.pixelSize: {
                if (block.blockType !== "heading")
                    return Theme.fontSize
                switch (block.level) {
                case 1: return 22
                case 2: return 19
                case 3: return 17
                }
                return Theme.fontSize + 1
            }
            font.weight: block.blockType === "heading" ? Font.DemiBold : Font.Normal
        }
    }

    Component {
        id: quoteComponent

        Item {
            implicitHeight: quoteText.implicitHeight

            Rectangle {
                width: 3
                height: parent.height
                color: Theme.border
            }
            RichText {
                id: quoteText
                x: 14
                width: parent.width - 14
                text: block.html
                color: Theme.muted
            }
        }
    }

    Component {
        id: ruleComponent

        Item {
            implicitHeight: 13

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: 1
                color: Theme.border
            }
        }
    }

    Component {
        id: codeComponent

        CodeBlock {
            html: block.html
            code: block.code
            language: block.language
        }
    }
}
