// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003: emulator only, a field that compares what arrives with
// expected.txt next to this file. Fake data only. Run with qmlscene; for another field, run a
// copy with "paste" below changed to "refuse", "reject", "replace" or "keys".
// Escape prints the comparison and the clipboard, then empties the field.
import QtQuick 2.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: window
    property string mode: "paste"

    function expected() {
        var request = new XMLHttpRequest()
        request.open("GET", Qt.resolvedUrl("expected.txt"), false)
        request.send()
        return request.responseText
    }

    initialPage: Component {
        Page {
            id: page
            property Item field: window.mode === "paste" ? area : window.mode === "keys" ? keys : edit
            property int pressed: 0
            property int released: 0

            function report() {
                var text = field === keys ? "" : field.text
                var want = window.expected()
                console.log("CHECK length=" + text.length + " expected=" + want.length + " equal=" + (text === want))
                console.log("CLIP " + JSON.stringify(Clipboard.text))
                if (field !== keys) field.text = ""
            }

            Keys.onPressed: if (event.key === Qt.Key_Escape) report()

            Label {
                x: Theme.paddingLarge
                y: parent.height - Theme.itemSizeLarge
                text: window.mode === "keys" ? "pressed " + page.pressed + ", released " + page.released
                                             : "length " + page.field.text.length
            }

            TextArea {
                id: area
                visible: window.mode === "paste"
                y: Theme.itemSizeLarge
                width: parent.width
                height: parent.height / 2
                focus: visible
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                onTextChanged: console.log("LENGTH " + text.length)
            }

            // A field that takes no paste: the key is used up before the editor sees it.
            TextEdit {
                id: edit
                visible: window.mode === "refuse" || window.mode === "reject" || window.mode === "replace"
                y: Theme.itemSizeLarge
                width: parent.width
                height: parent.height / 2
                focus: visible
                color: Theme.primaryColor
                font.pixelSize: Theme.fontSizeSmall
                wrapMode: TextEdit.Wrap
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                Keys.onPressed: {
                    if (event.key === Qt.Key_V && (event.modifiers & Qt.ControlModifier)) {
                        // "reject" reads the clipboard first and then drops what it read.
                        if (window.mode === "reject") console.log("REJECTED length=" + Clipboard.text.length)
                        // "replace" acts like another program that copies something meanwhile.
                        else if (window.mode === "replace") { console.log("REPLACED"); Clipboard.text = "theirs" }
                        else console.log("REFUSED")
                        event.accepted = true
                    }
                }
            }

            // Counts every key, to show that none stays down.
            Item {
                id: keys
                visible: window.mode === "keys"
                anchors.fill: parent
                focus: visible
                Keys.onPressed: {
                    ++page.pressed
                    if (event.key === Qt.Key_Escape) { console.log("KEYS pressed=" + page.pressed + " released=" + page.released); page.report() }
                    event.accepted = true
                }
                Keys.onReleased: { ++page.released; event.accepted = true }
            }

            Component.onCompleted: {
                // shows afterwards whether the clipboard was touched
                Clipboard.text = "sentinel"
                field.forceActiveFocus()
            }
        }
    }
}
