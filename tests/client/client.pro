# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Michele Brami

# REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: the bus class of the
# application against a stand-in service on a private bus.
TARGET = tst_client
CONFIG += testcase
QT = core dbus testlib
include($$PWD/../../common.pri)
INCLUDEPATH += $$PWD/../../app
HEADERS += $$PWD/../../app/client.h
SOURCES += tst_client.cpp $$PWD/../../app/client.cpp
LIBS += -L$$OUT_PWD/../../core -lflyingfishcore
PRE_TARGETDEPS += $$OUT_PWD/../../core/libflyingfishcore.a
