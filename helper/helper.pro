# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-FUNC-001, REQ-FUNC-002, REQ-SEC-006
TEMPLATE = app
TARGET = sfos-flying-fish-helper
# Gui serves images and the clipboard; the program creates no window.
QT = core gui dbus
CONFIG += console
include(../common.pri)
include(capture.pri)
include(input.pri)
include(text.pri)
LIBS += -L$$OUT_PWD/../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../core/libflyingfishcore.a
HEADERS += control.h link.h settings.h privileges.h busservice.h phonesource.h
SOURCES += main.cpp control.cpp link.cpp settings.cpp privileges.cpp busservice.cpp phonesource.cpp
# REQ-SEC-006: loaded at a random address, like the application.
QMAKE_LFLAGS += -pie
target.path = /usr/libexec/sfos-flying-fish
INSTALLS += target
