import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window

    required property var sessions
    // Tray, notifications, global shortcut (DesktopIntegration); null in tests and screenshots.
    property var desktop: null
    // The chat on screen. The manager always has one.
    readonly property var chat: sessions.current
    property bool sidebarOpen: width >= 720

    width: 1180
    height: 780
    minimumWidth: 480
    minimumHeight: 360
    visible: true
    title: window.chat && window.chat.title.length > 0 ? window.chat.title + " · Canalis" : "Canalis"
    color: Theme.bg

    Binding {
        target: window.sessions
        property: "dark"
        value: Theme.dark
    }

    // With a tray icon, closing only hides the window: running chats carry on.
    onClosing: close => {
        if (window.desktop && window.desktop.keepRunning) {
            close.accepted = false
            window.desktop.closeToTray()
        }
    }

    function showNotice(message) {
        noticeLabel.text = message
        notice.open()
    }

    Shortcut {
        sequence: StandardKey.Quit
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }
    Shortcut {
        sequence: "Ctrl+B"
        onActivated: window.sidebarOpen = !window.sidebarOpen
    }
    Shortcut {
        sequence: "Ctrl+N"
        onActivated: {
            window.sessions.newChat("")
            composer.focusInput()
        }
    }
    Shortcut {
        sequence: "Ctrl+K"
        onActivated: {
            window.sidebarOpen = true
            sidebar.focusSearch()
        }
    }

    // Transcripts change behind our back (the CLI in a terminal); look again when the window comes back.
    onActiveChanged: if (active) window.sessions.refresh()

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Sidebar {
            id: sidebar
            Layout.preferredWidth: 280
            Layout.fillHeight: true
            visible: window.sidebarOpen
            sessions: window.sessions
            onChatChosen: composer.focusInput()
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Rectangle {
                Layout.fillWidth: true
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
                    anchors.leftMargin: 8
                    anchors.rightMargin: 16
                    spacing: 10

                    ToolButton {
                        id: sidebarToggle
                        objectName: "sidebarToggle"
                        implicitWidth: 30
                        implicitHeight: 30
                        padding: 0
                        contentItem: Label {
                            text: "☰"
                            color: Theme.muted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: Theme.fontSize
                        }
                        background: Rectangle {
                            radius: Theme.radius
                            color: sidebarToggle.hovered ? Theme.rowHover : "transparent"
                        }
                        onClicked: window.sidebarOpen = !window.sidebarOpen
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: window.sidebarOpen ? "Hide chats (Ctrl+B)" : "Show chats (Ctrl+B)"
                    }

                    Label {
                        objectName: "chatTitle"
                        Layout.maximumWidth: parent.width * 0.45
                        text: window.chat.title.length > 0 ? window.chat.title : "New chat"
                        elide: Text.ElideRight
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
                        ToolTip.text: window.chat.connected ? "Agent process running"
                                                            : "Not running. It starts when you send a message."
                    }

                    Label {
                        objectName: "headerModel"
                        text: window.chat.modelName
                        visible: text.length > 0
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize

                        HoverHandler { id: modelHover }
                        ToolTip.visible: modelHover.hovered
                        ToolTip.text: "Model " + window.chat.model
                                      + (window.chat.backendVersion.length > 0 ? ", claude " + window.chat.backendVersion : "")
                    }

                    Item { Layout.fillWidth: true }

                    Label {
                        Layout.maximumWidth: window.width / 3
                        text: AppUtil.displayPath(window.chat.cwd)
                        elide: Text.ElideMiddle
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }

            ChatView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                chat: window.chat
            }

            Composer {
                id: composer
                Layout.fillWidth: true
                chat: window.chat
                onProblem: message => window.showNotice(message)
            }
        }
    }

    // Drop files anywhere on the window to attach them.
    DropArea {
        id: drop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: event => {
            if (event.hasUrls) {
                composer.attachUrls(event.urls)
                event.acceptProposedAction()
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 6
            visible: drop.containsDrag
            color: "transparent"
            radius: Theme.radius
            border.width: 2
            border.color: Theme.accent

            Label {
                anchors.centerIn: parent
                padding: 12
                text: "Drop to attach"
                color: Theme.text
                font.pixelSize: Theme.fontSize
                background: Rectangle { color: Theme.surface; radius: Theme.radius; border.width: 1; border.color: Theme.border }
            }
        }
    }

    Connections {
        target: window.desktop
        enabled: window.desktop !== null
        function onNewChatRequested() { composer.focusInput() }
    }

    Connections {
        target: window.sessions
        function onNotice(message) { window.showNotice(message) }
    }

    Popup {
        id: notice
        objectName: "notice"
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: parent.height - height - 120
        padding: 12
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.border
        }
        contentItem: Label {
            id: noticeLabel
            color: Theme.text
            font.pixelSize: Theme.smallFontSize + 1
        }
        onOpened: noticeTimer.restart()
        Timer {
            id: noticeTimer
            interval: 4000
            onTriggered: notice.close()
        }
    }

    Component.onCompleted: composer.focusInput()
}
