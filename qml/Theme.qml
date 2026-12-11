// Colours and sizes for the whole UI. Colours always come from the desktop's colour scheme (KDE: the
// active scheme, live), see src/ui/DesktopTheme. Flat: no glow, glass or gradients.
pragma Singleton
import QtQuick

QtObject {
    readonly property bool dark: DesktopTheme.dark

    readonly property color bg: DesktopTheme.bg
    readonly property color surface: DesktopTheme.surface
    readonly property color button: DesktopTheme.button
    readonly property color userBubble: DesktopTheme.userBubble
    readonly property color text: DesktopTheme.text
    readonly property color muted: DesktopTheme.muted
    readonly property color border: DesktopTheme.border
    readonly property color accent: DesktopTheme.accent
    readonly property color accentText: DesktopTheme.accentText
    readonly property color focus: DesktopTheme.focus
    readonly property color danger: DesktopTheme.danger
    readonly property color success: DesktopTheme.success
    readonly property color codeBg: DesktopTheme.codeBg
    readonly property color selection: DesktopTheme.selection
    readonly property color selectedText: DesktopTheme.selectedText
    readonly property color link: DesktopTheme.link
    readonly property color diffAddBg: DesktopTheme.diffAddBg
    readonly property color diffDelBg: DesktopTheme.diffDelBg
    readonly property color warning: DesktopTheme.warning
    readonly property color sidebar: DesktopTheme.sidebar
    readonly property color rowHover: DesktopTheme.rowHover
    readonly property color rowCurrent: DesktopTheme.rowCurrent
    readonly property color diffAddText: success
    readonly property color diffDelText: danger

    readonly property int fontSize: 15
    readonly property int smallFontSize: 12
    readonly property int codeFontSize: 13
    readonly property int contentWidth: 760
    readonly property int radius: 6
}
