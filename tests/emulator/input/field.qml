// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002: emulator only, shows and prints what injected input does. Fake data only.
// Run with qmlscene; for another page, run a copy with "text" below changed to "keys" or "touch".
import QtQuick 2.0
import Sailfish.Silica 1.0

ApplicationWindow {
    id: window
    property string mode: "text"

    initialPage: Component {
        Page {
            Label {
                visible: window.mode === "text"
                x: Theme.paddingLarge
                y: parent.height - Theme.itemSizeLarge
                // the printable ASCII characters, repeated as often as needed
                function expected(n) {
                    var s = ""
                    for (var i = 0; i < n; ++i) s += String.fromCharCode(32 + i % 95)
                    return s
                }
                text: "length " + field.text.length + ", equals ASCII sequence: " + (field.text === expected(field.text.length))
            }

            TextArea {
                id: field
                visible: window.mode === "text"
                y: Theme.itemSizeLarge
                width: parent.width
                height: parent.height / 2
                focus: visible
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                onTextChanged: console.log("TEXT " + JSON.stringify(text))
                Component.onCompleted: if (visible) forceActiveFocus()
            }

            Item {
                visible: window.mode === "keys"
                anchors.fill: parent
                focus: visible
                property string shown: ""
                function note(kind, event) {
                    var line = kind + " key=0x" + event.key.toString(16) + " mods=0x" + (event.modifiers >>> 0).toString(16)
                    console.log(line)
                    // modifier keys show in the counts and in "mods", not as lines of their own
                    var modifier = event.key >= Qt.Key_Shift && event.key <= Qt.Key_Alt
                    if (kind === "press") ++pressed; else ++released
                    if (kind === "press" && !modifier) shown = (shown + line + "\n").split("\n").slice(-30).join("\n")
                }
                property int pressed: 0
                property int released: 0
                Label { x: Theme.paddingLarge; y: parent.height - Theme.itemSizeLarge; text: "pressed " + parent.pressed + ", released " + parent.released }
                Keys.onPressed: { note("press", event); event.accepted = true }
                Keys.onReleased: { note("release", event); event.accepted = true }
                Component.onCompleted: if (visible) forceActiveFocus()
                Label { x: Theme.paddingLarge; y: Theme.itemSizeLarge; text: parent.shown; font.pixelSize: Theme.fontSizeSmall }
            }

            MultiPointTouchArea {
                id: area
                visible: window.mode === "touch"
                anchors.fill: parent
                property string shown: ""
                function note(kind, points) {
                    for (var i = 0; i < points.length; ++i) {
                        var p = points[i]
                        var line = kind + " id=" + p.pointId + " x=" + Math.round(p.sceneX) + " y=" + Math.round(p.sceneY)
                        console.log(line)
                        if (kind !== "move") shown = (shown + line + "\n").split("\n").slice(-30).join("\n")
                    }
                }
                onPressed: note("press", touchPoints)
                onUpdated: note("move", touchPoints)
                onReleased: note("release", touchPoints)
                onCanceled: note("cancel", touchPoints)
                Label { x: Theme.paddingLarge; y: Theme.itemSizeLarge; text: area.shown; font.pixelSize: Theme.fontSizeSmall }
            }
        }
    }
}
