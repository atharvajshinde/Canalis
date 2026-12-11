pragma ComponentBehavior: Bound
// A unified diff from the model's `diff` role: [{kind: " "|"+"|"-"|"~", oldNo, newNo, text}].
// Shows at most `maxLines` lines; the card offers "Show all" for the rest.
import QtQuick
import QtQuick.Controls

Rectangle {
    id: diffView

    required property var lines
    property int maxLines: 0          // 0: all
    property bool showNumbers: false  // only meaningful for whole files (Write)

    readonly property int shownCount: maxLines > 0 ? Math.min(maxLines, lines.length) : lines.length
    readonly property int hiddenCount: lines.length - shownCount

    implicitHeight: column.implicitHeight + 2
    color: Theme.codeBg
    radius: 4
    clip: true

    Column {
        id: column
        x: 1
        y: 1
        width: parent.width - 2

        Repeater {
            model: diffView.lines.slice(0, diffView.shownCount)

            delegate: Rectangle {
                id: line

                required property var modelData
                readonly property string kind: modelData.kind

                width: column.width
                implicitHeight: Math.max(lineText.implicitHeight, 18)
                color: kind === "+" ? Theme.diffAddBg : kind === "-" ? Theme.diffDelBg : "transparent"

                Label {
                    id: gutter
                    visible: diffView.showNumbers && line.kind !== "~"
                    width: diffView.showNumbers ? 34 : 0
                    horizontalAlignment: Text.AlignRight
                    text: line.modelData.newNo > 0 ? line.modelData.newNo : (line.modelData.oldNo > 0 ? line.modelData.oldNo : "")
                    color: Theme.muted
                    font.family: AppUtil.fixedFont
                    font.pixelSize: Theme.codeFontSize - 1
                    topPadding: 1
                }
                Label {
                    id: sign
                    x: gutter.width + 6
                    width: 12
                    visible: line.kind !== "~"
                    text: line.kind === " " ? "" : line.kind === "-" ? "−" : line.kind
                    color: line.kind === "+" ? Theme.diffAddText : Theme.diffDelText
                    font.family: AppUtil.fixedFont
                    font.pixelSize: Theme.codeFontSize
                    font.weight: Font.DemiBold
                }
                Text {
                    id: lineText
                    x: line.kind === "~" ? 8 : sign.x + sign.width + 2
                    width: line.width - x - 8
                    text: line.kind === "~" ? "⋯ " + line.modelData.text : line.modelData.text
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                    color: line.kind === "~" ? Theme.muted : Theme.text
                    font.family: AppUtil.fixedFont
                    font.pixelSize: line.kind === "~" ? Theme.smallFontSize : Theme.codeFontSize
                    font.italic: line.kind === "~"
                    topPadding: 1
                    bottomPadding: 1
                }
            }
        }
    }
}
