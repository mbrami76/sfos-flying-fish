# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-002, REQ-SEC-003, REQ-SEC-004: the phone application; unprivileged.
TEMPLATE = app
TARGET = sfos-flying-fish
QT = core gui quick qml dbus
CONFIG += link_pkgconfig sailfishapp_i18n
PKGCONFIG += sailfishapp
include(../common.pri)
HEADERS += client.h passworditem.h quitsignals.h
SOURCES += main.cpp client.cpp passworditem.cpp quitsignals.cpp
LIBS += -L$$OUT_PWD/../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../core/libflyingfishcore.a
OTHER_FILES += qml/sfos-flying-fish.qml qml/MainPage.qml qml/CoverPage.qml qml/GlanceButton.qml qml/GlanceText.qml
TRANSLATIONS += translations/sfos-flying-fish-it.ts
target.path = /usr/bin
qml.files = qml
qml.path = /usr/share/sfos-flying-fish
INSTALLS += target qml
