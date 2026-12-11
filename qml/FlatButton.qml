// A plain rectangular button. `primary` fills it with the signal colour.
import QtQuick
import QtQuick.Controls

Button {
    id: control

    property bool primary: false
    // Filled with the danger colour (destructive confirmations).
    property bool danger: false
    // Smaller, for inline bars.
    property bool compact: false

    padding: 0
    leftPadding: 14
    rightPadding: 14
    leftInset: 0
    rightInset: 0
    implicitHeight: compact ? 28 : 32
    font.pixelSize: compact ? Theme.fontSize - 2 : Theme.fontSize - 1
    hoverEnabled: true

    contentItem: Label {
        text: control.text
        font: control.font
        color: !control.enabled ? Theme.muted : (control.primary || control.danger) ? Theme.accentText : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: Theme.radius
        color: {
            if (!control.enabled)
                return Theme.codeBg
            if (control.danger)
                return control.down ? Qt.darker(Theme.danger, 1.15) : control.hovered ? Qt.lighter(Theme.danger, 1.08) : Theme.danger
            if (control.primary)
                return control.down ? Qt.darker(Theme.accent, 1.15) : control.hovered ? Qt.lighter(Theme.accent, 1.08) : Theme.accent
            return control.down ? Theme.border : control.hovered ? Theme.codeBg : Theme.surface
        }
        border.width: (control.primary || control.danger) ? 0 : 1
        border.color: Theme.border
    }
}
