// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-UX-001, REQ-COMP-003: a large button sized from the screen, at least 9 mm high.
import QtQuick 2.0
import QtQuick.Window 2.0 as Window
import Sailfish.Silica 1.0

BackgroundItem {
    id: button

    property alias text: label.text
    property real wantedHeight

    height: Math.max(wantedHeight, Math.ceil(Window.Screen.pixelDensity * 9))

    Rectangle {
        anchors.fill: parent
        radius: height / 6
        color: "transparent"
        border.color: label.color
        border.width: Math.max(1, Math.round(height / 40))
        opacity: button.enabled ? 1.0 : 0.4
    }

    GlanceText {
        id: label
        anchors.centerIn: parent
        width: parent.width * 0.9
        height: parent.height * 0.6
        color: button.highlighted ? Theme.highlightColor : Theme.primaryColor
        opacity: button.enabled ? 1.0 : 0.4
    }
}
