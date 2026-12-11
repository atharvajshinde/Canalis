import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window

    required property var chat

    width: 960
    height: 760
    minimumWidth: 480
    minimumHeight: 360
    visible: true
    title: "Canalis"
    color: Theme.bg

    Binding {
        target: window.chat
        property: "dark"
        value: Theme.dark
    }

    header: Rectangle {
        implicitHeight: 44
        color: Theme.bg

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: 10

            Label {
                text: "Canalis"
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
            }

            Rectangle {
                implicitWidth: 7
                implicitHeight: 7
                radius: 3.5
                color: window.chat.connected ? Theme.success : Theme.muted

                HoverHandler { id: statusHover }
                ToolTip.visible: statusHover.hovered
                ToolTip.text: window.chat.connected ? "Connected" : "Not connected"
            }

            Label {
                text: window.chat.model
                visible: text.length > 0
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize

                HoverHandler { id: modelHover }
                ToolTip.visible: modelHover.hovered && window.chat.backendVersion.length > 0
                ToolTip.text: "Model " + window.chat.model + ", claude " + window.chat.backendVersion
            }

            Item { Layout.fillWidth: true }

            Label {
                Layout.maximumWidth: window.width / 2
                text: AppUtil.displayPath(window.chat.cwd)
                elide: Text.ElideMiddle
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        ChatView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            chat: window.chat
        }

        Composer {
            id: composer
            Layout.fillWidth: true
            chat: window.chat
        }
    }

    Component.onCompleted: composer.focusInput()
}
