# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-001, REQ-COMP-001, REQ-SEC-006
TEMPLATE = app
TARGET = sfos-flying-fish-net
QT = core
CONFIG += console link_pkgconfig
PKGCONFIG += openssl
include(../common.pri)
LIBS += -L$$OUT_PWD/../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../core/libflyingfishcore.a
HEADERS += server.h settings.h tls.h
SOURCES += main.cpp server.cpp settings.cpp tls.cpp
# REQ-SEC-006: loaded at a random address, like the application.
QMAKE_LFLAGS += -pie
target.path = /usr/libexec/sfos-flying-fish
INSTALLS += target
