// Colours and sizes for the whole UI. Follows the system light/dark setting.
// Palette: ink on paper with one signal colour (a muted teal-blue). Flat: no glow, glass or gradients.
pragma Singleton
import QtQuick

QtObject {
    readonly property bool dark: AppUtil.themeOverride.length > 0 ? AppUtil.themeOverride === "dark"
                                                                  : Application.styleHints.colorScheme === Qt.ColorScheme.Dark

    readonly property color bg: dark ? "#16191c" : "#f5f6f7"
    readonly property color surface: dark ? "#1d2125" : "#ffffff"
    readonly property color userBubble: dark ? "#252b30" : "#e7ecef"
    readonly property color text: dark ? "#e3e6e8" : "#1d2125"
    readonly property color muted: dark ? "#9aa0a7" : "#5f656c"
    readonly property color border: dark ? "#30363c" : "#d6dadf"
    readonly property color accent: dark ? "#5fa8c2" : "#1f6f8b"
    readonly property color accentText: dark ? "#0f1316" : "#ffffff"
    readonly property color danger: dark ? "#ef8a80" : "#b3261e"
    readonly property color success: dark ? "#7fbf8e" : "#2e7d46"
    readonly property color codeBg: dark ? "#1f2428" : "#eef1f3"
    readonly property color selection: dark ? "#2f5566" : "#b9dbe8"
    // Diff lines: tinted backgrounds, sign in the stronger colour.
    readonly property color diffAddBg: dark ? "#1d3124" : "#e4f1e7"
    readonly property color diffDelBg: dark ? "#3a2422" : "#f7e3e1"
    readonly property color diffAddText: success
    readonly property color diffDelText: danger
    readonly property color warning: dark ? "#e0b46a" : "#8a5a00"

    readonly property int fontSize: 15
    readonly property int smallFontSize: 12
    readonly property int codeFontSize: 13
    readonly property int contentWidth: 760
    readonly property int radius: 6
}
