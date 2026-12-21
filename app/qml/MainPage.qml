// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-FUNC-003, REQ-UX-001, REQ-COMP-003
import QtQuick 2.6
import Sailfish.Silica 1.0
import FlyingFish 1.0

Page {
    id: page

    readonly property var bus: client

    allowedOrientations: Orientation.All

    // Unit of the glance block: everything down to the Stop button fits in 95 % of the screen.
    readonly property real unit: height / 100
    readonly property real content: width * 0.95

    Binding {
        target: client
        property: "shown"
        value: Qt.application.active && page.status === PageStatus.Active
    }

    function stopReason(reason) {
        if (reason === 1) return qsTr("Stopped after too many failed logins")
        if (reason === 2) return qsTr("Stopped because the service was shutting down")
        if (reason === 4) return qsTr("Stopped because the application that started it ended")
        return reason === 3 ? qsTr("Stopped") : ""
    }

    function problem(code) {
        switch (code) {
        case Client.NoProblem: return ""
        case Client.Unavailable: return qsTr("The service is not available")
        case Client.Denied: return qsTr("Access to the service is denied")
        case Client.TimedOut: return qsTr("The service does not answer")
        case Client.StartFailed: return qsTr("The server could not start")
        default: return qsTr("The service reported an error")
        }
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height

        Column {
            id: column
            width: parent.width
            topPadding: page.unit * 2
            bottomPadding: page.unit * 3
            spacing: page.unit

            GlanceText {
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 5
                color: Theme.highlightColor
                text: "Flying Fish"
            }

            GlanceText {
                visible: !client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 12
                font.pixelSize: page.unit * 3.5
                wrapMode: Text.WordWrap
                text: qsTr("Shows this screen in a PC web browser and lets the PC control the phone.")
            }

            GlanceButton {
                visible: !client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                wantedHeight: page.unit * 16
                enabled: !client.starting
                text: qsTr("Start")
                onClicked: client.start()
            }

            GlanceText {
                visible: !client.running && text !== ""
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 7
                font.pixelSize: page.unit * 3.5
                wrapMode: Text.WordWrap
                color: Theme.highlightColor
                text: page.stopReason(client.stopText)
            }

            PasswordText {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 15
                client: page.bus
                color: Theme.highlightColor
            }

            GlanceText {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 3.5
                color: Theme.secondaryColor
                text: client.urls.length ? qsTr("Type on the PC") : qsTr("No USB or Wi-Fi address")
            }

            Repeater {
                model: client.running ? client.urls : []
                GlanceText {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: page.content
                    height: page.unit * 5.5
                    text: modelData
                }
            }

            GlanceText {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 3.5
                color: Theme.secondaryColor
                text: client.shortFingerprint !== "" ? qsTr("Certificate fingerprint")
                                                     : qsTr("Certificate not ready")
            }

            GlanceText {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 4.5
                font.family: "monospace"
                text: client.shortFingerprint
            }

            GlanceText {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 6
                font.bold: client.connected
                color: client.connected ? Theme.highlightColor : Theme.primaryColor
                text: !client.connected ? qsTr("No PC connected")
                                        : client.peer !== "" ? qsTr("Connected: %1").arg(client.peer)
                                                             : qsTr("Connected")
            }

            // Also offered when the status cannot be read, so that a running server can be stopped.
            GlanceButton {
                visible: client.running
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                wantedHeight: page.unit * 13
                text: qsTr("Stop")
                onClicked: client.stop()
            }

            GlanceText {
                visible: client.problem !== Client.NoProblem
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                height: page.unit * 5
                color: Theme.highlightColor
                text: page.problem(client.problem)
            }

            GlanceButton {
                visible: client.problem !== Client.NoProblem
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content * 0.6
                wantedHeight: page.unit * 9
                text: qsTr("Try again")
                onClicked: client.retry()
            }

            // Below the glance block: platform sizes.
            Label {
                visible: client.running && client.fullFingerprint !== ""
                anchors.horizontalCenter: parent.horizontalCenter
                width: page.content
                topPadding: Theme.paddingLarge
                horizontalAlignment: Text.AlignHCenter
                textFormat: Text.PlainText
                font.family: "monospace"
                font.pixelSize: Theme.fontSizeExtraSmall
                fontSizeMode: Text.HorizontalFit
                color: Theme.secondaryColor
                text: client.fullFingerprint
            }

            TextSwitch {
                enabled: client.known
                automaticCheck: false
                checked: client.forceAscii
                text: qsTr("Type accents as plain letters (ASCII)")
                onClicked: client.setForceAscii(!client.forceAscii)
            }
        }

        VerticalScrollDecorator {}
    }
}
