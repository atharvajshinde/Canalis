// Tool output: monospace, selectable, scrolls inside the card once it is taller than `maxHeight`.
import QtQuick
import QtQuick.Controls

Rectangle {
    id: outputView

    required property string text
    property bool error: false
    property int maxHeight: 320

    implicitHeight: Math.min(output.implicitHeight, maxHeight) + 2
    color: Theme.codeBg
    radius: 4

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: 1
        contentWidth: width
        contentHeight: output.implicitHeight
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        ScrollBar.vertical: ScrollBar { policy: flick.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

        TextEdit {
            id: output
            objectName: "toolOutput"
            width: flick.width
            padding: 8
            text: outputView.text
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.WrapAnywhere
            readOnly: true
            selectByMouse: true
            color: outputView.error ? Theme.danger : Theme.text
            selectionColor: Theme.selection
            selectedTextColor: Theme.selectedText
            font.family: AppUtil.fixedFont
            font.pixelSize: Theme.codeFontSize - 1
            // Read output is "N<tab>line"; 4 columns keeps it compact.
            tabStopDistance: metrics.averageCharacterWidth * 4
        }

        FontMetrics {
            id: metrics
            font: output.font
        }
    }
}
