// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-003, REQ-SEC-004
import QtQuick 2.0
import Sailfish.Silica 1.0
import Nemo.Notifications 1.0

ApplicationWindow {
    id: window

    initialPage: Component { MainPage {} }
    cover: Component { CoverPage {} }
    allowedOrientations: defaultAllowedOrientations

    Notification {
        id: notice
        appName: "Flying Fish"
        appIcon: "sfos-flying-fish"
        urgency: Notification.Normal
    }

    function announce(summary, body) {
        notice.summary = summary
        notice.body = body
        notice.previewSummary = summary
        notice.previewBody = body
        notice.publish()
    }

    Connections {
        target: client
        onPcConnected: window.announce(qsTr("PC connected"), peer)
        onPcDisconnected: window.announce(qsTr("PC disconnected"), "")
        onNoticeClosed: notice.close()
    }
}
