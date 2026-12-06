import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: window
    visible: true
    width: 1120
    height: 740
    minimumWidth: 650
    minimumHeight: 420
    title: qsTr("Pair IDE")
    color: "#131619"
    Material.theme: Material.Dark
    Material.accent: ide.accent
    property bool updating: false
    property string displayedFile: ""

    function saveFile() {
        if (ide.active === "" || ide.guest)
            return
        if (ide.needsPath())
            savePicker.open()
        else
            ide.save("")
    }

    function syncEditor() {
        const next = ide.content
        const sameFile = displayedFile === ide.active
        if (sameFile && editor.text === next)
            return
        const before = editor.text
        let start = 0
        let tail = 0
        while (start < before.length && start < next.length && before[start] === next[start])
            ++start
        while (tail < before.length - start && tail < next.length - start &&
               before[before.length - 1 - tail] === next[next.length - 1 - tail])
            ++tail
        const previousEnd = before.length - tail
        const delta = next.length - before.length
        const cursor = editor.cursorPosition
        updating = true
        if (sameFile) {
            if (previousEnd > start)
                editor.remove(start, previousEnd)
            const insertion = next.substring(start, next.length - tail)
            if (insertion.length)
                editor.insert(start, insertion)
            if (before !== next)
                editor.cursorPosition = cursor < start ? cursor :
                    cursor >= previousEnd ? cursor + delta : start + insertion.length
        } else {
            editor.text = next
            editor.cursorPosition = 0
            viewport.contentY = 0
            viewport.contentX = 0
        }
        displayedFile = ide.active
        updating = false
    }

    FileDialog {
        id: openPicker
        title: qsTr("Open a file")
        onAccepted: ide.open(selectedFile)
    }
    FileDialog {
        id: savePicker
        title: qsTr("Save file")
        fileMode: FileDialog.SaveFile
        onAccepted: ide.save(selectedFile)
    }
    Dialog {
        id: quitDialog
        anchors.centerIn: Overlay.overlay
        title: qsTr("Discard unsaved edits?")
        standardButtons: Dialog.Yes | Dialog.Cancel
        onAccepted: Qt.quit()
    }
    onClosing: close => {
        if (ide.dirty) {
            close.accepted = false
            quitDialog.open()
        }
    }

    Dialog {
        id: session
        width: Math.min(window.width - 48, 460)
        anchors.centerIn: Overlay.overlay
        title: qsTr("Collaborate")
        modal: true
        standardButtons: Dialog.Close
        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Host a workspace or join a friend on the same local network.")
            }
            Label {
                Layout.fillWidth: true
                visible: ide.hosting
                wrapMode: Text.WrapAnywhere
                color: ide.accent
                text: ide.address
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: hostAddress
                    Layout.fillWidth: true
                    placeholderText: qsTr("Host address")
                    visible: !ide.hosting
                }
                SpinBox {
                    id: port
                    editable: true
                    from: 1024
                    to: 65535
                    value: 4242
                    visible: !ide.hosting
                }
            }
            TextField {
                id: joinCode
                Layout.fillWidth: true
                placeholderText: qsTr("Join code")
                visible: !ide.hosting
            }
            RowLayout {
                Button {
                    text: qsTr("Host")
                    visible: !ide.hosting && !ide.guest
                    onClicked: ide.host(port.value)
                }
                Button {
                    text: qsTr("Join")
                    visible: !ide.hosting
                    enabled: hostAddress.text.trim().length > 0 && joinCode.text.trim().length > 0
                    onClicked: { ide.join(hostAddress.text, port.value, joinCode.text); session.close() }
                }
                Button {
                    text: qsTr("Copy join code")
                    visible: ide.hosting
                    onClicked: ide.copyCode()
                }
                Button {
                    text: qsTr("Stop sharing")
                    visible: ide.hosting
                    onClicked: ide.stop()
                }
            }
            Label {
                Layout.fillWidth: true
                text: ide.status
                wrapMode: Text.WordWrap
            }
        }
    }

    Shortcut { sequences: [StandardKey.New]; enabled: !ide.guest; context: Qt.ApplicationShortcut; onActivated: ide.newFile() }
    Shortcut { sequences: [StandardKey.Open]; enabled: !ide.guest; context: Qt.ApplicationShortcut; onActivated: openPicker.open() }
    Shortcut { sequences: [StandardKey.Save]; context: Qt.ApplicationShortcut; onActivated: window.saveFile() }
    Shortcut { sequences: [StandardKey.Close]; enabled: !ide.guest && ide.active !== ""; context: Qt.ApplicationShortcut; onActivated: ide.closeFile() }
    Shortcut { sequence: "Ctrl+Shift+J"; context: Qt.ApplicationShortcut; onActivated: session.open() }
    Shortcut { sequences: [StandardKey.Quit]; context: Qt.ApplicationShortcut; onActivated: window.close() }
    Connections { target: ide; function onChanged() { window.syncEditor() } }
    Component.onCompleted: syncEditor()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 64
            color: "#191d22"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 22
                anchors.rightMargin: 18
                spacing: 8
                Label {
                    text: qsTr("Pair IDE")
                    font.pixelSize: 21
                    font.bold: true
                    color: "#f1f2f5"
                }
                Item { Layout.fillWidth: true }
                ToolButton { text: qsTr("New"); visible: !ide.guest; onClicked: ide.newFile() }
                ToolButton { text: qsTr("Open"); visible: !ide.guest; onClicked: openPicker.open() }
                ToolButton { text: qsTr("Save"); visible: !ide.guest; enabled: ide.active !== ""; onClicked: window.saveFile() }
                Button { text: qsTr("Collaborate"); highlighted: true; onClicked: session.open() }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            color: "#20252c"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                Flickable {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentWidth: tabs.implicitWidth
                    clip: true
                    Row {
                        id: tabs
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Repeater {
                            model: ide.tabs
                            delegate: TabButton {
                                required property var modelData
                                width: Math.min(240, implicitWidth)
                                text: modelData.name + (modelData.dirty ? " •" : "")
                                checked: ide.active === modelData.id
                                onClicked: { ide.select(modelData.id); editor.forceActiveFocus() }
                            }
                        }
                    }
                }
                ToolButton {
                    text: qsTr("Close tab")
                    visible: !ide.guest && ide.active !== ""
                    onClicked: ide.closeFile()
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Rectangle {
                width: 64
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                color: "#171b20"
                clip: true
                Label {
                    x: 6
                    y: 16 - viewport.contentY
                    width: 44
                    visible: ide.active !== ""
                    horizontalAlignment: Text.AlignRight
                    font: editor.font
                    text: {
                        const numbers = []
                        const visibleLines = Math.min(editor.lineCount, 100000)
                        const lineHeight = metrics.lineSpacing
                        const first = Math.max(0, Math.floor((viewport.contentY - 16) / lineHeight))
                        const count = Math.ceil(viewport.height / lineHeight) + 2
                        for (let line = first; line < Math.min(first + count, visibleLines); ++line)
                            numbers.push(String(line + 1))
                        return numbers.join("\n")
                    }
                    transform: Translate {
                        y: Math.max(0, Math.floor((viewport.contentY - 16) / metrics.lineSpacing)) * metrics.lineSpacing
                    }
                    color: "#8290a0"
                }
            }
            Flickable {
                id: viewport
                anchors.fill: parent
                anchors.leftMargin: 64
                clip: true
                visible: ide.active !== ""
                ScrollBar.vertical: ScrollBar {}
                ScrollBar.horizontal: ScrollBar {}
                TextArea.flickable: TextArea {
                    id: editor
                    textFormat: TextEdit.PlainText
                    Component.onCompleted: highlighter.attach(textDocument)
                    readOnly: !ide.ready || ide.active === ""
                    selectByMouse: true
                    wrapMode: TextEdit.NoWrap
                    color: "#e4e9f0"
                    selectionColor: "#385b7b"
                    font.family: "monospace"
                    font.pixelSize: 15
                    topPadding: 16
                    bottomPadding: 16
                    leftPadding: 16
                    rightPadding: 24
                    background: null
                    onTextChanged: {
                        if (!window.updating && window.displayedFile === ide.active && !readOnly)
                            ide.edit(text)
                    }
                    Keys.onTabPressed: event => {
                        if (readOnly)
                            return
                        if (selectionStart !== selectionEnd)
                            remove(selectionStart, selectionEnd)
                        insert(cursorPosition, "    ")
                        event.accepted = true
                    }
                }
            }
            FontMetrics { id: metrics; font: editor.font }
            Label {
                anchors.centerIn: parent
                visible: ide.active === ""
                text: ide.guest ? qsTr("Waiting for a shared file") : qsTr("Open a file or start a new one")
                color: "#a4aebb"
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: "#191d22"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                Label {
                    Layout.fillWidth: true
                    text: ide.status
                    elide: Text.ElideRight
                    color: "#aeb9c7"
                }
                Label {
                    text: qsTr("%n connected", "", ide.people)
                    visible: ide.hosting || ide.guest
                    color: ide.accent
                }
                Label { text: qsTr("UTF-8"); color: "#aeb9c7" }
            }
        }
    }
}
