pragma ComponentBehavior: Bound
// Conversations grouped by project folder: new chat, search, open, rename, fork, move to trash.
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Rectangle {
    id: sidebar
    objectName: "sidebar"

    required property var sessions
    // A chat was picked or created: the window moves focus to the composer.
    signal chatChosen()

    color: Theme.sidebar

    function focusSearch() { search.forceActiveFocus(); search.selectAll() }

    // The chat being renamed. Kept here, not in the row, so it survives the list changing.
    property string renamingId: ""

    function projectName(path) {
        const parts = path.split("/").filter(p => p.length > 0)
        return parts.length > 0 ? parts[parts.length - 1] : path
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.bottomMargin: 6
            spacing: 6

            FlatButton {
                objectName: "newChatButton"
                Layout.fillWidth: true
                compact: true
                text: "New chat"
                onClicked: {
                    sidebar.sessions.newChat("")
                    sidebar.chatChosen()
                }
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: "New chat in " + AppUtil.displayPath(sidebar.sessions.defaultCwd) + " (Ctrl+N)"
            }
            FlatButton {
                objectName: "newChatFolderButton"
                compact: true
                text: "Folder…"
                onClicked: folderDialog.open()
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: "New chat in another folder"
            }
        }

        TextField {
            id: search
            objectName: "sidebarSearch"
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            Layout.bottomMargin: 6
            placeholderText: "Search chats"
            placeholderTextColor: Theme.muted
            color: Theme.text
            selectionColor: Theme.selection
            selectedTextColor: Theme.selectedText
            font.pixelSize: Theme.smallFontSize + 1
            leftPadding: 8
            rightPadding: 8
            implicitHeight: 30
            background: Rectangle {
                radius: Theme.radius
                color: Theme.surface
                border.width: 1
                border.color: search.activeFocus ? Theme.focus : Theme.border
            }
            onTextChanged: searchDelay.restart()
            Keys.onEscapePressed: text = ""
        }

        Timer {
            id: searchDelay
            interval: 120
            onTriggered: sidebar.sessions.query = search.text
        }

        ListView {
            id: list
            objectName: "sessionList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: sidebar.sessions.list
            boundsBehavior: Flickable.StopAtBounds
            bottomMargin: 8
            ScrollBar.vertical: ScrollBar {}

            section.property: "cwd"
            section.criteria: ViewSection.FullString
            section.delegate: Item {
                id: header
                required property string section
                readonly property bool collapsed: sidebar.sessions.collapsedProjects.indexOf(section) >= 0
                width: ListView.view.width
                height: 34

                HoverHandler { id: headerHover }

                MouseArea {
                    anchors.fill: parent
                    onClicked: sidebar.sessions.toggleProject(header.section)
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 8
                    anchors.topMargin: 8
                    spacing: 6

                    Label {
                        text: header.collapsed ? "▸" : "▾"
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize
                    }
                    Label {
                        Layout.fillWidth: true
                        text: sidebar.projectName(header.section)
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize
                        font.weight: Font.DemiBold

                        HoverHandler { id: nameHover }
                        ToolTip.visible: nameHover.hovered
                        ToolTip.delay: 600
                        ToolTip.text: AppUtil.displayPath(header.section)
                    }
                    ToolButton {
                        id: projectNewChat
                        objectName: "projectNewChat"
                        visible: headerHover.hovered
                        implicitWidth: 22
                        implicitHeight: 22
                        padding: 0
                        contentItem: Label {
                            text: "+"
                            color: Theme.muted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: Theme.fontSize
                        }
                        background: Rectangle {
                            radius: Theme.radius
                            color: projectNewChat.hovered ? Theme.rowHover : "transparent"
                        }
                        onClicked: {
                            sidebar.sessions.newChat(header.section)
                            sidebar.chatChosen()
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: "New chat in this folder"
                    }
                }
            }

            delegate: Item {
                id: row
                required property int index
                required property string sessionId
                required property string title
                required property string when
                required property bool live
                required property bool busy
                required property bool pending
                required property bool current
                required property bool collapsed
                readonly property bool renaming: sidebar.renamingId === sessionId

                objectName: "sessionRow_" + sessionId
                width: ListView.view.width
                height: collapsed && !current ? 0 : 34
                visible: height > 0

                function startRename() { sidebar.renamingId = sessionId }
                function beginEdit() {
                    renameField.text = title
                    renameField.forceActiveFocus()
                    renameField.selectAll()
                }
                // Enter, or clicking away, keeps a changed title; Escape drops it.
                function finishEdit(keep) {
                    if (!renaming)
                        return
                    if (keep && renameField.text.trim() !== title)
                        sidebar.sessions.rename(sessionId, renameField.text)
                    sidebar.renamingId = ""
                }
                onRenamingChanged: if (renaming) Qt.callLater(beginEdit)
                Component.onCompleted: if (renaming) Qt.callLater(beginEdit)

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    radius: Theme.radius
                    color: row.current ? Theme.rowCurrent : rowHover.hovered ? Theme.rowHover : "transparent"
                }

                HoverHandler { id: rowHover }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: mouse => {
                        if (mouse.button === Qt.RightButton) {
                            rowMenu.openFor(row)
                            return
                        }
                        if (row.renaming)
                            return
                        sidebar.sessions.open(row.sessionId)
                        sidebar.chatChosen()
                    }
                    onDoubleClicked: row.startRename()
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 14
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        visible: !row.renaming
                        text: row.title
                        elide: Text.ElideRight
                        color: Theme.text
                        font.pixelSize: Theme.smallFontSize + 1
                    }

                    TextField {
                        id: renameField
                        objectName: "renameField"
                        Layout.fillWidth: true
                        visible: row.renaming
                        color: Theme.text
                        selectionColor: Theme.selection
                        selectedTextColor: Theme.selectedText
                        font.pixelSize: Theme.smallFontSize + 1
                        leftPadding: 4
                        rightPadding: 4
                        topPadding: 2
                        bottomPadding: 2
                        background: Rectangle {
                            radius: 4
                            color: Theme.surface
                            border.width: 1
                            border.color: Theme.focus
                        }
                        onAccepted: row.finishEdit(true)
                        Keys.onEscapePressed: row.finishEdit(false)
                        onActiveFocusChanged: if (!activeFocus) row.finishEdit(true)
                    }

                    // Status: waiting for an answer, working, or process up. Static marks, no animation.
                    Label {
                        visible: row.pending && !row.renaming
                        text: "!"
                        color: Theme.warning
                        font.pixelSize: Theme.smallFontSize + 1
                        font.weight: Font.Bold
                        HoverHandler { id: pendingHover }
                        ToolTip.visible: pendingHover.hovered
                        ToolTip.text: "Waiting for a permission answer"
                    }
                    Rectangle {
                        visible: (row.busy || row.live) && !row.pending && !row.renaming
                        implicitWidth: 7
                        implicitHeight: 7
                        radius: 3.5
                        color: row.busy ? Theme.accent : "transparent"
                        border.width: row.busy ? 0 : 1
                        border.color: Theme.muted
                        HoverHandler { id: liveHover }
                        ToolTip.visible: liveHover.hovered
                        ToolTip.text: row.busy ? "Working" : "Agent process running"
                    }
                    Label {
                        visible: !row.renaming
                        text: row.when
                        color: Theme.muted
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 32
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: sidebar.sessions.query.length > 0 ? "No chats match." : "No past chats yet."
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize + 1
            }
        }

        Label {
            objectName: "liveCount"
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.topMargin: 4
            text: sidebar.sessions.liveCount === 1 ? "1 agent process running"
                : sidebar.sessions.liveCount + " agent processes running"
            color: Theme.muted
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
            ToolTip.visible: liveHover2.hovered
            ToolTip.delay: 600
            ToolTip.text: "At most " + sidebar.sessions.maxLive + " run at once. Idle ones close and resume when you write again."
            HoverHandler { id: liveHover2 }
        }
    }

    // Keep the chat on screen in view in the list (opened from --open, Ctrl+N, a fork...).
    function revealCurrent() {
        if (!sidebar.sessions.current)
            return
        const row = sidebar.sessions.list.indexOf(sidebar.sessions.current.sessionId)
        if (row >= 0)
            list.positionViewAtIndex(row, ListView.Contain)
    }
    Connections {
        target: sidebar.sessions
        function onCurrentChanged() { Qt.callLater(sidebar.revealCurrent) }
    }
    Connections {
        target: sidebar.sessions.list
        function onCountChanged() { Qt.callLater(sidebar.revealCurrent) }
    }

    Menu {
        id: rowMenu
        objectName: "sessionMenu"
        property var target: null
        function openFor(r) {
            target = r
            popup()
        }

        MenuItem {
            text: "Rename"
            onTriggered: rowMenu.target.startRename()
        }
        MenuItem {
            text: "Fork"
            onTriggered: {
                sidebar.sessions.fork(rowMenu.target.sessionId)
                sidebar.chatChosen()
            }
        }
        MenuSeparator {}
        MenuItem {
            text: "Move to trash…"
            enabled: rowMenu.target !== null && !rowMenu.target.busy
            onTriggered: {
                trashDialog.sessionId = rowMenu.target.sessionId
                trashDialog.open()
            }
        }
    }

    Dialog {
        id: trashDialog
        objectName: "trashDialog"
        property string sessionId: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent.width - 48)
        modal: true
        padding: 20
        background: Rectangle {
            radius: Theme.radius
            color: Theme.surface
            border.width: 1
            border.color: Theme.border
        }

        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: "Move this chat to the trash?"
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
            }
            Label {
                Layout.fillWidth: true
                text: "“" + sidebar.sessions.titleOf(trashDialog.sessionId) + "”\n\nIts transcript goes to the desktop "
                      + "trash, so it can be restored from there."
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.smallFontSize + 1
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                FlatButton {
                    text: "Cancel"
                    compact: true
                    onClicked: trashDialog.close()
                }
                FlatButton {
                    objectName: "confirmTrash"
                    text: "Move to trash"
                    compact: true
                    danger: true
                    onClicked: {
                        sidebar.sessions.remove(trashDialog.sessionId)
                        trashDialog.close()
                    }
                }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: "New chat in folder"
        currentFolder: "file://" + sidebar.sessions.defaultCwd
        onAccepted: {
            sidebar.sessions.newChatInFolder(selectedFolder)
            sidebar.chatChosen()
        }
    }
}
