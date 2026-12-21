// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006, REQ-COMP-003: a line sized from the screen, not from the font setting; its text is
// never read as markup.
import QtQuick 2.0
import QtQuick.Window 2.0 as Window
import Sailfish.Silica 1.0

Text {
    textFormat: Text.PlainText
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter
    color: Theme.primaryColor
    font.family: Theme.fontFamily
    font.pixelSize: Math.max(1, height * 0.7)
    fontSizeMode: Text.Fit
    minimumPixelSize: Math.round(Window.Screen.pixelDensity * 1.5)
    elide: Text.ElideRight
}
